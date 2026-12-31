// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The history of a line (include/openrts/signalling/history.hpp): what is kept is played again to the
// same state byte for byte.
//
//   openrts_signalling_history_test
//       the simulator's line: every recording of tests/data/signalling played with a history kept beside
//       it; the text there and back, going back and on, the five minutes and the memory's limit
//   openrts_signalling_history_test <game folder>
//       the same on Kuban with trains, shunting, cancels, stretches turned, the clock set
//   openrts_signalling_history_test <game folder> <route> <minutes> [<seed> [<trains> [off]]]
//       on a route, with the numbers: the memory, the times, the text's size; off: with no history and no
//       comparison, for the time the server's step takes without them; history: with the history alone
//   openrts_signalling_history_test --learning <folder>
//       writes the learning station's situations as tests made of cases (tests/data/signalling/cases)

#include <openrts/core/core.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/signalling/canonical.hpp>
#include <openrts/signalling/case_file.hpp>
#include <openrts/signalling/history.hpp>
#include <openrts/signalling/review.hpp>
#include <openrts/signalling/signal_test.hpp>
#include <openrts/signalling/sim/recording.hpp>
#include <openrts/signalling/sim/simulator.hpp>
#include <openrts/ui/text.hpp>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <vector>

#if defined(OPENRTS_WITH_ROUTES)
#include "signalling_exercise.hpp"
#include "test_temp.hpp"
#endif

namespace {

using namespace openrts;
using namespace openrts::signalling;
namespace sim = openrts::signalling::sim;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

[[nodiscard]] double ms_since(const std::chrono::steady_clock::time_point from) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
}

struct Cost {
    double play_ms = 0.0, write_ms = 0.0, read_ms = 0.0;
    std::size_t text = 0;
};

// The record played again comes to the state it ended with; so does the one read back from its text.
Cost same(const HistoryRecord& record, const std::string& name) {
    Cost cost;
    auto began = std::chrono::steady_clock::now();
    const auto differs = repeat_difference(record, 12);
    cost.play_ms = ms_since(began);
    std::string lines;
    for (const auto& line : differs) lines += "\n      " + line;
    check(differs.empty(), name + ": played again it comes to another state" + lines);
    began = std::chrono::steady_clock::now();
    const auto text = canonical_text(history_value(record));
    cost.write_ms = ms_since(began);
    cost.text = text.size();
    began = std::chrono::steady_clock::now();
    const auto parsed = core::json5::parse(text);
    HistoryRecord back;
    const auto error = parsed.ok() ? history_from(*parsed.value, record.infra, back) : parsed.error;
    cost.read_ms = ms_since(began);
    check(error.empty(), name + ": its text does not read: " + error);
    if (!error.empty()) return cost;
    check(canonical_text(history_value(back)) == text, name + ": its text read and written again is another one");
    check(back.end_world && repeat_difference(back, 1).empty(), name + ": read from its text it comes to another state");
    return cost;
}

// Going back and on comes to the states of going on alone.
void places(const HistoryRecord& record, const std::string& name) {
    std::map<Tick, std::string> states;
    HistoryPlayer player(record, 50);
    const auto span = record.end - record.base.tick();
    const auto wanted = [&](const Tick t) { return (t - record.base.tick()) % (span / 12 + 1) == 0; };
    states.emplace(player.tick(), state_hash(player.world().state(), *record.infra));
    while (player.step())
        if (wanted(player.tick())) states.emplace(player.tick(), state_hash(player.world().state(), *record.infra));
    check(player.tick() == record.end && player.same_end(), name + ": the player does not end where the record does");
    bool ok = true;
    for (auto it = states.rbegin(); it != states.rend(); ++it) {
        player.seek(it->first);
        ok = ok && player.tick() == it->first && state_hash(player.world().state(), *record.infra) == it->second;
    }
    for (const auto& [tick, hash] : states) {
        player.seek(tick);
        ok = ok && player.tick() == tick && state_hash(player.world().state(), *record.infra) == hash;
    }
    check(ok, name + ": gone back it shows another state than on the way there");
}

[[nodiscard]] std::string read_file(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

[[nodiscard]] std::shared_ptr<const sim::Line> learning_line() {
    return sim::load_line(std::filesystem::path(OPENRTS_SOURCE_DIR) / "arm" / "demo" / "sim-line.json5").line;
}

// Every recording of a simulator's session: the faults, the responsible commands, the trains cut and joined. The
// history begins with the session, or anywhere in it.
void recordings() {
    std::string error;
    const std::filesystem::path root(OPENRTS_SOURCE_DIR);
    const auto line = learning_line();
    check(line != nullptr, "the simulator's line");
    if (!line) return;
    std::size_t count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(root / "tests" / "data" / "signalling")) {
        if (entry.path().extension() != ".json5") continue;
        const auto name = entry.path().filename().string();
        const auto read = sim::read_recording(read_file(entry.path()), *line);
        check(read.ok(), name + ": " + read.error);
        if (!read.ok()) continue;
        ++count;
        const auto& recording = *read.recording;
        for (const Tick base_every : {Tick{600}, Tick{170}}) {
            auto sim = sim::start_from(recording.start, line, error);
            check(sim != nullptr, name + ": " + error);
            if (!sim) break;
            const History::Options options{.keep = base_every == 600 ? Tick{3000} : Tick{500}, .base_every = base_every};
            History history(sim->world(), sim->start_s(), options);
            sim->set_watcher(&history);
            std::size_t next = 0;
            std::size_t looked = 0;
            while (next < recording.inputs.size() && recording.inputs[next].tick < sim->tick()) ++next;
            while (sim->tick() < recording.end_tick) {
                while (next < recording.inputs.size() && recording.inputs[next].tick == sim->tick()) sim->replay(recording.inputs[next++]);
                (void)sim->step();
                if (sim->tick() % 2311 == 0 && looked++ < 6) (void)same(history.record(), name + " at tick " + std::to_string(sim->tick()));
            }
            check(sim->hash() == recording.end_hash, name + ": a history beside it changes nothing");
            const auto record = history.record();
            (void)same(record, name);
            places(record, name);
            const auto size = history.size();
            check(size.to - size.from >= (std::min)(options.keep, size.to) || size.from == 0, name + ": it is shorter than it was asked to be");
            check(size.to - size.from < options.keep + 2 * options.base_every, name + ": it is longer than it was asked to be");
            sim->set_watcher(nullptr);
        }
    }
    check(count >= 8, "the recordings are found");
}

// The check itself sees a history that lacks something: one input less, a train's move gone, another start.
void a_wrong_one_is_seen() {
    std::string error;
    const std::filesystem::path root(OPENRTS_SOURCE_DIR);
    const auto line = learning_line();
    const auto read = line ? sim::read_recording(read_file(root / "tests" / "data" / "signalling" / "01-route.json5"), *line) : sim::ReadResult{};
    if (!read.ok()) return;
    auto sim = sim::start_from(read.recording->start, line, error);
    History history(sim->world(), sim->start_s(), {});
    sim->set_watcher(&history);
    for (std::size_t next = 0; sim->tick() < 1500;) {
        while (next < read.recording->inputs.size() && read.recording->inputs[next].tick == sim->tick()) sim->replay(read.recording->inputs[next++]);
        (void)sim->step();
    }
    sim->set_watcher(nullptr);
    const auto whole = history.record();
    check(repeat_difference(whole).empty(), "the whole of it comes to the same state");
    std::size_t commands = 0, moves = 0;
    for (std::size_t i = 0; i < whole.inputs.size(); ++i) {
        const bool command = std::holds_alternative<Command>(whole.inputs[i].what);
        const bool move = std::holds_alternative<HistoryTrain>(whole.inputs[i].what);
        if ((!command || commands != 0) && (!move || moves == 6)) continue;
        if (command) ++commands;
        else if (++moves != 6) continue;
        auto less = whole;
        less.inputs.erase(less.inputs.begin() + static_cast<std::ptrdiff_t>(i));
        check(!repeat_difference(less).empty(), command ? "a command left out is seen" : "a train's move left out is seen");
    }
    check(commands == 1 && moves >= 6, "there were a command and moves to leave out");
}

// A case's file: written, its head read alone, the whole read again and played.
void cases() {
    const auto line = learning_line();
    if (!line) return;
    sim::Simulator sim(line, line->scenario);
    History history(sim.world(), sim.start_s(), {});
    sim.set_watcher(&history);
    for (int i = 0; i < 700; ++i) (void)sim.step();
    sim.set_watcher(nullptr);
    SignalCase one;
    one.head = {.made = "2026-12-31 01:02:03", .time = "12:00:10", .tick = sim.tick(), .route = "Учебная", .infra = sim.infra().hash, .corrections = "abc", .program = "openRTS 0.0.0",
                .rules = rules_version, .from = "console", .signal = "Берёзово:Н", .station = "Берёзово", .name = "Н", .words = "горит \"жёлтый\", а путь\\боковой",
                .expected = "two_yellow", .game = "Y Y", .native = "yellow"};
    one.card = canon::object();
    canon::put(one.card, "station", canon::text("Берёзово"));
    one.history = history.record();
    const auto text = write_case(one);
    check(is_case(text) && !is_case(canonical_text(history_value(one.history))), "a case is known by its text");
    // A server's snapshot is looked at too, a trainer's own goes on in the trainer.
    const auto moment = world_snapshot(sim.world(), sim.start_s());
    check(is_world_snapshot(moment) && !is_world_snapshot(text) && !is_world_snapshot(sim::write_snapshot(sim)), "a server's snapshot is known by its text");
    SignalCase looked;
    check(read_looked_at(moment, line->infra, looked).empty() && looked.history.end == sim.tick(), "a server's snapshot reads as a history of one moment");
    CaseHead head;
    check(read_case_head(std::string_view(text).substr(0, 4096), head).empty() && head == one.head, "the head reads from the file's beginning");
    SignalCase back;
    const auto error = read_case(text, line->infra, back);
    check(error.empty() && back.head == one.head && back.card.is_object(), "the case reads: " + error);
    check(error.empty() && repeat_difference(back.history).empty(), "... and plays to the same state");
    check(write_case(back) == text, "... and is written again the same");
    std::string as_crlf;
    for (const char c : text) as_crlf += c == '\n' ? std::string("\r\n") : std::string(1, c);
    check(read_case_head(as_crlf, head).empty() && head == one.head, "a file whose lines another program has ended its own way reads too");
    check(!read_case("{format: 1}", line->infra, back).empty() && !read_case_head("{}", head).empty(), "what is no case does not read");
    check(case_words("  a\n\tb\x01 c ") == "a b c" && case_words(std::string(1000, 'x')).size() == case_words_limit && case_words("Ж\xD0") == "Ж", "the words are one line, not too long, whole characters");
    for (const auto aspect : case_aspects()) check(aspect_from(aspect_key(aspect)) == aspect && !aspect_text(aspect).empty(), "an aspect's key and words");
    // A player's name in who asked for a route is taken out, and the record plays to its end all the same.
    {
        sim::Simulator other(line, line->scenario);
        History kept(other.world(), other.start_s(), {.keep = 100, .base_every = 50});
        other.set_watcher(&kept);
        const auto& in = *line->infra;
        const auto ask = [&](const char* from, const char* to) {
            (void)other.submit({0, 0, Role::server, {}}, SetRoute{.start = in.signal(from), .end = {.section = in.section(to)}, .source = "игрок Пётр (поезд № 7)"});
        };
        for (int i = 0; i < 400; ++i) {
            if (i == 20) ask("Берёзово:Н", "Берёзово:3П");
            if (i == 390) ask("Берёзово:Ч", "Берёзово:4П");
            (void)other.step();
        }
        other.set_watcher(nullptr);
        auto record = kept.record();
        const auto named = [&] {
            const auto written = canonical_text(history_value(record));
            std::size_t count = 0;
            for (auto at = written.find("Пётр"); at != std::string::npos; at = written.find("Пётр", at + 1)) ++count;
            return count;
        };
        check(named() >= 3, "a player's name is in the base, in a command and in the end: " + std::to_string(named()));
        change_sources(record, [](const std::string& source) { return source == "игрок Пётр (поезд № 7)" ? std::string("игрок (поезд № 7)") : source; });
        check(named() == 0 && repeat_difference(record).empty(), "... and nowhere once it is taken out, the end is the same");
    }
    // What happened in it, as a list.
    const auto list = review(back.history);
    check(list.same_end && !list.events.empty(), "the list comes with the same end");
    check(std::is_sorted(list.events.begin(), list.events.end(), [](const ReviewEvent& a, const ReviewEvent& b) { return a.tick < b.tick; }), "... in time's order");
    // Each change of a signal's light is there, at the tick the state has it.
    HistoryPlayer player(back.history);
    std::size_t lights = 0;
    for (const auto& e : list.events) {
        if (e.kind != ReviewEvent::Kind::native) continue;
        ++lights;
        player.seek(e.tick);
        const auto now = player.world().state().signals[ix(e.signal)].shown;
        player.seek(e.tick - 1);
        check(e.text.find(aspect_text(now)) != std::string::npos && player.world().state().signals[ix(e.signal)].shown != now, "a light's change stands at its tick: " + e.text);
    }
    check(lights > 0, "some lights changed");
    const auto entry = line->infra->signal("Берёзово:Н");
    const auto sections = signal_sections(*line->infra, entry);
    std::size_t of = 0;
    for (const auto& e : list.events) of += concerns(e, entry, sections, *line->infra) ? 1 : 0;
    check(of > 0 && of < list.events.size(), "a signal's own part of it is less than the whole: " + std::to_string(of) + " of " + std::to_string(list.events.size()));
    // Gone on from in the trainer, a copy of its own: the interlocking as it stood, the trains on the same sections.
    for (const Tick at : {Tick{0}, Tick{200}, Tick{450}, player.end()}) {
        player.seek(at);
        const auto was = canonical_text(player.world().save());
        auto next = sim::Simulator::go_on(line, player);
        check(canonical_text(next->world().save()) == was, "the trainer goes on from the same state");
        const auto stood = player.world().state().sections;
        (void)next->step();
        std::size_t moved = 0;
        for (std::size_t i = 0; i < stood.size(); ++i) moved += next->world().state().sections[i].occupancy == stood[i].occupancy ? 0 : 1;
        check(moved == 0, "its first step leaves every section as it was: " + std::to_string(moved));
        std::string bad;
        const auto again = sim::read_snapshot(sim::write_snapshot(*next), line, bad);
        check(again && again->hash() == next->hash(), "... and it is saved and read as any other: " + bad);
        for (int i = 0; i < 600; ++i) (void)next->step();
        check(canonical_text(player.world().save()) == was, "the history is left as it was");
    }
    // Between a console and the server.
    CaseAsk ask{.what = CaseAsk::What::report, .signal = "Берёзово:Н", .words = "не то", .expected = "yellow"};
    CaseAsk got;
    check(case_ask_from(case_ask_text(ask), got).empty() && got.what == ask.what && got.signal == ask.signal && got.words == ask.words && got.expected == ask.expected, "a report goes there");
    check(case_ask_from("{\"what\":\"case_report\",\"expected\":\"purple\"}", got).empty() && got.expected.empty(), "an aspect that is none is left out");
    CaseAnswer answer{.what = CaseAsk::What::list, .cases = {one.head, one.head}}, told;
    check(is_case_message(case_answer_text(answer)) && case_answer_from(case_answer_text(answer), told).empty() && told.cases == answer.cases, "the list comes back");
    answer = {.what = CaseAsk::What::open, .file = "case-1.json5", .text = text};
    check(case_answer_from(case_answer_text(answer), told).empty() && told.text == text && told.file == answer.file, "a case's text comes whole");
}

// With no memory to keep it, it is short and says so; it still plays.
void memory() {
    std::string error;
    const std::filesystem::path root(OPENRTS_SOURCE_DIR);
    const auto line = learning_line();
    if (!line) return;
    const auto read = sim::read_recording(read_file(root / "tests" / "data" / "signalling" / "01-route.json5"), *line);
    if (!read.ok()) return;
    auto sim = sim::start_from(read.recording->start, line, error);
    History history(sim->world(), sim->start_s(), {.most_bytes = 60000});
    sim->set_watcher(&history);
    std::size_t most = 0;
    for (const auto& input : read.recording->inputs) {
        while (sim->tick() < input.tick) {
            (void)sim->step();
            most = (std::max)(most, history.size().bytes);
        }
        sim->replay(input);
    }
    for (int i = 0; i < 4000; ++i) (void)sim->step();
    const auto size = history.size();
    check(size.cut_short, "the limit of the memory took the oldest, and it says so");
    check(most < 120000, "the memory stays by its limit (" + std::to_string(most) + ")");
    const auto record = history.record();
    check(record.cut_short, "... the record says so too");
    (void)same(record, "a history cut short");
    sim->set_watcher(nullptr);
}

// --- The tests made of cases

struct Made {
    std::size_t tests = 0, wider = 0; // wider: more than the station and the stretches beside it was needed
    double make_ms = 0.0, run_ms = 0.0;
    std::size_t text = 0, least = 0, sections = 0;
};

// Up to `limit` of a record's own moments when a signal's light changed, made into tests: each shows on its piece of
// the line what the whole line showed, before its text and after it.
Made tests_of(const HistoryRecord& record, const std::string& name, const std::size_t limit, const std::filesystem::path& folder = {}) {
    Made made;
    const auto& in = *record.infra;
    std::vector<const ReviewEvent*> lights;
    const auto list = review(record);
    for (const auto& e : list.events)
        if (e.kind == ReviewEvent::Kind::native && e.signal != SignalId::none && e.tick > record.base.tick()) lights.push_back(&e);
    HistoryPlayer whole(record);
    const std::size_t step = std::max<std::size_t>(1, lights.size() / std::max<std::size_t>(limit, 1));
    for (std::size_t i = step / 2; i < lights.size(); i += step) {
        const auto& e = *lights[i];
        const auto about = name + ", " + in.at(e.signal).key + " at " + std::to_string(e.tick);
        whole.seek(e.tick);
        const auto shown = whole.world().state().signals[ix(e.signal)].shown;
        SignalTest test;
        test.expected = shown;
        test.grounds = "a check";
        auto began = std::chrono::steady_clock::now();
        const auto error = make_signal_test(record, e.signal, e.tick, test);
        made.make_ms = std::max(made.make_ms, ms_since(began));
        check(error.empty(), about + ": no test is made of it: " + error);
        if (!error.empty()) continue;
        ++made.tests;
        const auto text = write_signal_test(test);
        SignalTest back;
        const auto wrong = read_signal_test(text, back);
        check(wrong.empty(), about + ": the test does not read: " + wrong);
        if (!wrong.empty()) continue;
        began = std::chrono::steady_clock::now();
        const auto again = run_signal_test(back);
        made.run_ms = std::max(made.run_ms, ms_since(began));
        check(test.shown == shown && again == shown, about + ": the piece shows " + std::string(aspect_key(again)) + ", the whole line " + std::string(aspect_key(shown)));
        std::string differs;
        for (const auto& line : text_difference(text, write_signal_test(back), 4)) differs += "\n      " + line;
        check(differs.empty(), about + ": read and written again it is another text" + differs);
        const auto& piece = *back.history.infra;
        check(piece.hash == test.history.infra->hash && canonical_text(infrastructure_whole_value(piece)) == canonical_text(infrastructure_whole_value(*test.history.infra)),
              about + ": the piece reads as another one");
        if (piece.sections.size() > piece_of(in, e.signal, 1)->sections.size()) ++made.wider;
        made.text = std::max(made.text, text.size());
        made.least = made.least == 0 ? text.size() : std::min(made.least, text.size());
        made.sections = std::max(made.sections, piece.sections.size());
        if (!folder.empty()) std::ofstream(folder / (std::to_string(made.tests) + ".json5"), std::ios::binary) << text;
    }
    return made;
}

// A situation of the learning station: the routes set at Берёзово one after another, no trains.
struct Situation {
    const char* file;
    const char* signal;
    std::vector<std::pair<const char*, const char*>> routes; // from, to: their keys
    Aspect expected;
    const char* grounds;
};
[[nodiscard]] const std::vector<Situation>& situations() {
    static const std::vector<Situation> list{
        {"01-side-track", "Берёзово:Н", {{"Берёзово:Н", "Берёзово:3П"}}, Aspect::two_yellow, "РУ-56-2018, с. 13: приём на боковой путь"},
        {"02-side-track-through",
         "Берёзово:Н",
         {{"Берёзово:Н", "Берёзово:3П"}, {"Берёзово:Н3", "Берёзово:Пр-I-1"}},
         Aspect::two_yellow_flashing,
         "РУ-56-2018, с. 13: приём на боковой путь, выходной открыт"},
        {"03-side-track-departure", "Берёзово:Н3", {{"Берёзово:Н3", "Берёзово:Пр-I-1"}}, Aspect::green, "РУ-56-2018, с. 13, 21: у выходного с бокового пути двух жёлтых нет"},
        {"04-main-track", "Берёзово:Н", {{"Берёзово:Н", "Берёзово:IП"}}, Aspect::yellow, "РУ-56-2018, с. 13: приём на главный путь с остановкой"},
        {"05-before-the-entry", "", {{"Берёзово:Н", "Берёзово:3П"}}, Aspect::yellow_flashing, "РУ-56-2018, с. 13: следующий открыт с двумя жёлтыми"},
    };
    return list;
}
[[nodiscard]] std::string test_of(const Situation& s, const std::shared_ptr<const sim::Line>& line, SignalTest& test) {
    sim::Scenario scenario;
    scenario.controls.push_back({"Берёзово", Control::dsp, 1}); // else its automation sets the through routes
    sim::Simulator sim(line, scenario);
    const auto& in = *line->infra;
    History history(sim.world(), sim.start_s(), {});
    sim.set_watcher(&history);
    const auto run = [&](const int ticks) {
        for (int i = 0; i < ticks; ++i) (void)sim.step();
    };
    run(20);
    for (const auto& [from, to] : s.routes) {
        (void)sim.submit({0, 0, Role::server, {}}, SetRoute{.start = in.signal(from), .end = {.section = in.section(to)}});
        run(40);
    }
    run(40);
    sim.set_watcher(nullptr);
    auto signal = in.signal(s.signal);
    if (*s.signal == '\0') // the block signal before the entry signal
        for (std::size_t i = 0; i < in.signals.size(); ++i)
            if (in.signals[i].kind == SignalKind::block && in.signals[i].block_next == in.signal(s.routes.front().first)) signal = static_cast<SignalId>(i);
    test = {};
    test.expected = s.expected;
    test.grounds = s.grounds;
    return make_signal_test(history.record(), signal, sim.tick(), test);
}

void tests_from_cases() {
    const auto line = learning_line();
    if (!line) return;
    const auto& in = *line->infra;
    // The recordings: trains, shunting, faults, responsible commands with their confirmations.
    std::string error;
    Made all;
    for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::path(OPENRTS_SOURCE_DIR) / "tests" / "data" / "signalling")) {
        if (entry.path().extension() != ".json5") continue;
        const auto name = entry.path().filename().string();
        const auto read = sim::read_recording(read_file(entry.path()), *line);
        if (!read.ok()) continue;
        auto sim = sim::start_from(read.recording->start, line, error);
        History history(sim->world(), sim->start_s(), {.keep = 9000});
        sim->set_watcher(&history);
        std::size_t next = 0;
        while (next < read.recording->inputs.size() && read.recording->inputs[next].tick < sim->tick()) ++next;
        while (sim->tick() < read.recording->end_tick) {
            while (next < read.recording->inputs.size() && read.recording->inputs[next].tick == sim->tick()) sim->replay(read.recording->inputs[next++]);
            (void)sim->step();
        }
        sim->set_watcher(nullptr);
        const auto made = tests_of(history.record(), name, 12);
        check(made.tests > 0, name + ": some tests are made of it");
        all.tests += made.tests;
        all.wider += made.wider;
        all.sections = std::max(all.sections, made.sections);
    }
    check(all.sections < in.sections.size(), "a test has a piece of the line, not all of it: " + std::to_string(all.sections) + " of " + std::to_string(in.sections.size()));
    std::cout << "signalling history: " << all.tests << " tests made of the recordings, " << all.wider << " of a wider piece\n";
    // A piece too small to show the same is not taken: begun with the station alone, or the stretch, it is widened.
    {
        sim::Simulator sim(line, line->scenario);
        History history(sim.world(), sim.start_s(), {});
        sim.set_watcher(&history);
        for (int i = 0; i < 2500; ++i) (void)sim.step();
        sim.set_watcher(nullptr);
        const auto record = history.record();
        std::size_t wider = 0, tried = 0;
        for (std::size_t i = 0; i < in.signals.size(); ++i) {
            const auto id = static_cast<SignalId>(i);
            SignalTest test;
            test.grounds = "a check";
            if (!make_signal_test(record, id, record.end, test, 0).empty()) continue;
            ++tried;
            check(test.shown == sim.world().state().signals[i].shown && run_signal_test(test) == test.shown, in.signals[i].key + ": the piece it was widened to shows the same");
            if (test.history.infra->sections.size() > piece_of(in, id, 0)->sections.size()) ++wider;
        }
        check(tried == in.signals.size() && wider > 0 && wider < tried, "a piece is widened where it has to be: " + std::to_string(wider) + " of " + std::to_string(tried));
    }
    // The learning station's situations: as they are kept in the repository.
    for (const auto& s : situations()) {
        SignalTest test;
        error = test_of(s, line, test);
        check(error.empty() && test.shown == s.expected, std::string(s.file) + ": " + error + std::string(aspect_key(test.shown)) + " is shown");
    }
    // What makes no test: no grounds, a moment there is not, no signal.
    sim::Simulator sim(line, line->scenario);
    History history(sim.world(), sim.start_s(), {});
    sim.set_watcher(&history);
    for (int i = 0; i < 100; ++i) (void)sim.step();
    sim.set_watcher(nullptr);
    const auto record = history.record();
    const auto entry = in.signal("Берёзово:Н");
    SignalTest test;
    test.grounds = " \n ";
    check(!make_signal_test(record, entry, 50, test).empty(), "no grounds, no test");
    test.grounds = "ответ движенца";
    check(!make_signal_test(record, entry, record.base.tick(), test).empty(), "a moment nothing comes before is no test: its light is worked out by no rule");
    check(!make_signal_test(record, entry, record.end + 1, test).empty() && !make_signal_test(record, SignalId::none, 50, test).empty(), "nothing to check, no test");
    check(make_signal_test(record, entry, 50, test).empty() && test.tick == 50 && test.history.end == 50 && !test.history.end_world, "a test of a moment inside the history ends there");
    auto text = write_signal_test(test);
    SignalTest back;
    check(is_signal_test(text) && !is_case(text) && !is_world_snapshot(text) && read_signal_test(text, back).empty(), "a test is known by its text");
    const auto at = text.find("ответ движенца");
    check(at != std::string::npos && !read_signal_test(text.erase(at, std::string("ответ движенца").size()), back).empty(), "a file with its grounds taken out is no test");
}

// What was seen beside the interlocking: as it was at every moment, back and on.
void seen() {
    std::string error;
    const auto line = learning_line();
    if (!line) return;
    sim::Simulator sim(line, sim::Scenario{});
    History history(sim.world(), sim.start_s(), {.keep = 200, .base_every = 60});
    sim.set_watcher(&history);
    const auto signal = static_cast<SignalId>(0);
    for (int i = 0; i < 1000; ++i) {
        (void)sim.step();
        if (i % 50 == 10) history.lights(signal, {.lights = {.yellow = static_cast<std::uint8_t>(i % 100 == 10 ? 1 : 2)}, .aspect = 3});
        if (i == 905) history.seen({.number = 7, .signal = signal, .difference = Difference::speed, .cause = "rule", .game = {.yellow = 1}, .native = Aspect::green});
        if (i == 950) history.seen({.number = 7, .over = true, .signal = signal});
        if (i == 960) history.clock(sim.start_s() + 3600);
    }
    const auto record = history.record();
    (void)same(record, "a history with what was seen");
    HistoryPlayer player(record, 40);
    const auto lit = [&](const Tick tick) {
        player.seek(tick);
        const auto* game = player.game(signal);
        return game ? static_cast<int>(game->lights.yellow) : -1;
    };
    check(lit(930) == 1 && lit(980) == 2 && lit(915) == 1 && lit(910) == 2, "the lights are those of the moment, back and on");
    player.seek(920);
    check(player.cases().size() == 1 && player.cases().front().number == 7, "a difference stands from its beginning");
    player.seek(960);
    check(player.cases().empty() && player.start_s() == sim.start_s(), "... to its end");
    player.seek(970);
    check(player.start_s() == sim.start_s() + 3600, "the clock set is the clock from then on");
    player.seek(905);
    check(player.cases().empty() && player.start_s() == sim.start_s(), "... and not before");
    sim.set_watcher(nullptr);
}

#if defined(OPENRTS_WITH_ROUTES)

struct Watched {
    std::size_t looked = 0;
    Cost most;
    History::Size size;
    Made made;
};

// The tests made of a real route's last minutes; and once its stations are derived another way (other limits of the
// route search, a section under another name) the case itself is refused, while its tests go on.
[[nodiscard]] Made tests_of_route(const HistoryRecord& record, const std::string& route, const std::filesystem::path& data, const std::size_t limit) {
    const auto& in = *record.infra;
    const auto folder = data / "signalling" / "tests";
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    const auto made = tests_of(record, route, limit, folder);
    check(made.tests >= 6, route + ": tests are made of its history: " + std::to_string(made.tests));
    check(made.sections < in.sections.size(), route + ": a test has a piece of the line, not all of it");
    auto search = RouteBuildOptions{}.search;
    search.max_variants = 1;
    auto value = infrastructure_value(in, search);
    for (auto& [key, member] : value.members)
        if (key == "sections" && !member.items.empty()) member.items[member.items.size() / 2].items[0].string += " (другая)";
    std::shared_ptr<Infrastructure> other;
    const auto error = infrastructure_from(value, other);
    check(error.empty() && other && other->hash != in.hash, route + ": a line derived another way is another line: " + error);
    if (!other) return made;
    HistoryRecord there;
    const auto parsed = core::json5::parse(canonical_text(history_value(record)));
    check(parsed.ok() && !history_from(*parsed.value, other, there).empty(), route + ": the history itself does not read on it");
    std::size_t passed = 0;
    for (std::size_t n = 1; n <= made.tests; ++n) { // its own: another route's may lie there, run by hand in one folder
        SignalTest test;
        if (read_signal_test(read_file(folder / (std::to_string(n) + ".json5")), test).empty() && run_signal_test(test) == test.expected) ++passed;
    }
    check(passed == made.tests, route + ": the tests go on all the same: " + std::to_string(passed) + " of " + std::to_string(made.tests));
    return made;
}

// The history of a real route's line, played again every so often while the traffic runs.
Watched watched(const std::filesystem::path& root, const std::string& route, const std::filesystem::path& data, const double minutes, const std::uint32_t seed,
                const std::size_t trains, const double every_s, tests::Result& result, const bool off = false, const bool compare = true, const std::size_t cases = 8) {
    Watched w;
    double next = every_s;
    bool clock = false;
    result = tests::exercise(
        root, route, data, !off && compare, minutes, seed, trains, [&](server::SignallingRouteHost& host, server::GameServer&, double) { if (off) host.keep_history(false); },
        [&](server::SignallingRouteHost& host, server::GameServer& game, const double now) {
            if (!clock && now > minutes * 30.0) {
                clock = true;
                game.set_time(18.5 * 3600.0);
            }
            if (off || now < next) return;
            next += every_s;
            const auto record = host.history().record();
            const auto cost = same(record, route + " at " + std::to_string(static_cast<int>(now)) + " s");
            if (w.looked++ % 3 == 0) places(record, route);
            w.most.play_ms = (std::max)(w.most.play_ms, cost.play_ms);
            w.most.write_ms = (std::max)(w.most.write_ms, cost.write_ms);
            w.most.read_ms = (std::max)(w.most.read_ms, cost.read_ms);
            w.most.text = (std::max)(w.most.text, cost.text);
            const auto size = host.history().size();
            if (size.bytes > w.size.bytes) w.size = size;
            if (w.made.tests == 0 && now + every_s > minutes * 60.0) w.made = tests_of_route(record, route, data, cases);
            // The last time a case is written as the server's console writes one, of a signal the two differ at
            // (by hand: <folder>/signalling/cases, to be looked at with openrts-arm --play).
            if (now + every_s <= minutes * 60.0) return;
            HistoryPlayer player(record);
            player.seek(player.end());
            const auto& in = *record.infra;
            auto chosen = SignalId::none;
            for (const auto& c : player.cases()) chosen = c.signal;
            for (std::size_t i = 0; i < in.signals.size() && chosen == SignalId::none; ++i)
                if (in.signals[i].kind == SignalKind::entry && player.game(static_cast<SignalId>(i))) chosen = static_cast<SignalId>(i);
            if (chosen == SignalId::none || in.at(chosen).station == StationId::none) {
                // A stretch's signal has no station to be named by: the first entry signal then.
                for (std::size_t i = 0; i < in.signals.size(); ++i)
                    if (in.signals[i].kind == SignalKind::entry && player.game(static_cast<SignalId>(i))) chosen = static_cast<SignalId>(i);
            }
            // The console's line is made of the texts it is sent: the history plays to the same state on it too.
            {
                auto files = console_files(host.line(), route, route, RouteBuildOptions{}.search);
                sim::LineFiles texts;
                texts.main = std::move(files.main);
                texts.texts = std::move(files.texts);
                const auto line = sim::load_line(std::move(texts));
                check(line.ok() && line.line->infra->hash == in.hash, "the console's line is the server's: " + line.error);
                if (line.ok()) {
                    HistoryRecord there;
                    const auto parsed = core::json5::parse(canonical_text(history_value(record)));
                    const auto error = parsed.ok() ? history_from(*parsed.value, line.line->infra, there) : parsed.error;
                    check(error.empty(), "the history reads on the console's line: " + error);
                    const auto differs = repeat_difference(there);
                    for (const auto& one : differs) std::cout << "    " << one << '\n';
                    check(differs.empty(), "the history plays to the same state on the console's line");
                }
            }
            if (chosen != SignalId::none)
                std::cout << "signalling history: " << host.command({"signalling", "case", in.at(in.at(chosen).station).name, in.at(chosen).name, "показывает", "не", "то"}) << '\n';
        });
    return w;
}

void print(const Watched& w, const std::string& name) {
    std::cout << "signalling history: " << name << ": played again " << w.looked << " times; at most " << static_cast<double>(w.size.bytes) / 1048576.0 << " MB ("
              << w.size.bases << " bases " << static_cast<double>(w.size.base_bytes) / 1048576.0 << " MB, " << w.size.inputs << " inputs, " << w.size.seen
              << " seen, " << static_cast<double>(w.size.to - w.size.from) * 0.1 << " s); a base " << w.size.base_ms << " ms, the longest " << w.size.base_ms_max
              << " ms; played in " << w.most.play_ms << " ms, written in " << w.most.write_ms << " ms, read in " << w.most.read_ms << " ms; the text "
              << static_cast<double>(w.most.text) / 1048576.0 << " MB\n";
    std::cout << "signalling history: " << name << ": " << w.made.tests << " tests made of it, " << w.made.wider << " of a wider piece; made in " << w.made.make_ms
              << " ms at most, run in " << w.made.run_ms << " ms; " << static_cast<double>(w.made.least) / 1024.0 << " to " << static_cast<double>(w.made.text) / 1024.0
              << " KB, " << w.made.sections << " sections at most\n";
}

void routes(const std::filesystem::path& root) {
    const auto data = tests::test_temp_folder("openrts_signalling_history_test");
    struct Clean {
        std::filesystem::path folder;
        ~Clean() {
            std::error_code e;
            std::filesystem::remove_all(folder, e);
        }
    } clean{data};
    tests::Result result;
    const auto w = watched(root, "kuban_rts", data, 12.0, 31, 8, 100.0, result);
    if (!result.error.empty()) check(false, result.error);
    if (!result.ran) return;
    print(w, "Kuban");
    check(w.looked >= 6, "the history is played again as the traffic runs");
    check(result.trains > 0 && result.used > 0 && result.turns > 0 && result.cancelled > 0, "trains run by routes, routes are cancelled, stretches turn");
    check(w.size.inputs > 100 && w.size.seen > 100, "trains, commands and lights are kept");
    check(w.size.to - w.size.from >= 3000, "five minutes are kept");
}

#endif

} // namespace

int main(int argc, char** argv) {
    ui::set_ui_language(ui::UiLanguage::english);
    if (argc == 3 && std::string(argv[1]) == "--learning") {
        const auto line = learning_line();
        for (const auto& s : situations()) {
            SignalTest test;
            const auto error = line ? test_of(s, line, test) : std::string("no line");
            check(error.empty() && test.shown == s.expected, std::string(s.file) + ": " + error + std::string(aspect_key(test.shown)) + " is shown");
            if (error.empty()) std::ofstream(std::filesystem::path(argv[2]) / (std::string(s.file) + ".json5"), std::ios::binary) << write_signal_test(test);
        }
        return failures == 0 ? 0 : 1;
    }
#if defined(OPENRTS_WITH_ROUTES)
    if (argc >= 4) {
        core::Utf8CommandLine command_line(argc, argv);
        core::utf8_console();
        tests::Result result;
        const std::string how = argc >= 7 ? argv[6] : "";
        const bool off = how == "off";
        const auto w = watched(argv[1], argv[2], std::filesystem::current_path(), std::atof(argv[3]), argc >= 5 ? static_cast<std::uint32_t>(std::atoi(argv[4])) : 31u,
                               argc >= 6 ? static_cast<std::size_t>(std::atoi(argv[5])) : 12u, how.empty() ? 60.0 : 1e9, result, off, how.empty(), 40);
        tests::print(result, argv[2]);
        if (how.empty()) print(w, argv[2]);
        std::cout << (failures == 0 ? "the same every time\n" : "NOT the same\n");
        return failures == 0 ? 0 : 1;
    }
    if (argc >= 2) {
        routes(std::filesystem::path(argv[1]));
        if (failures == 0) std::cout << "signalling history: all checks passed\n";
        return failures == 0 ? 0 : 1;
    }
#else
    (void)argc;
    (void)argv;
#endif
    recordings();
    a_wrong_one_is_seen();
    cases();
    tests_from_cases();
    memory();
    seen();
    if (failures == 0) std::cout << "signalling history: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
