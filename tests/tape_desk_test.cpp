// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The drivers' speed recorder tapes handed in to the server (tape_desk.hpp;
// docs/tape.md, "Handed in for decoding"): the zip of a tape and its journal
// there and back, a report as its text there and back, a tape sent in pieces
// kept and decoded, what is refused and why, one server's tapes listed by
// the next.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include <openrts/core/zip_archive.hpp>
#include <openrts/server/tape_desk.hpp>
#include <openrts/simulation/tape.hpp>
#include <openrts/tape/archive.hpp>
#include <openrts/tape/files.hpp>
#include <openrts/tape/journal.hpp>
#include <openrts/ui/text.hpp>

#include "test_temp.hpp"

namespace {

using namespace openrts;
namespace fs = std::filesystem;
using State = net::v2::TapeAnswer::State;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Ten minutes: moving off, 20 s at 80 km/h under a limit of 60, stopped.
fs::path write_tape(const fs::path& folder, const std::string& name) {
    fs::create_directories(folder);
    const auto file = folder / tape::from_utf8(name + "_trainlog_rts.txt");
    std::ofstream out(file, std::ios::binary);
    for (int i = 0; i < 600; ++i) {
        simulation::TapeRecord r;
        r.velocity = i < 10 ? 0.0f : i < 200 ? 15.0f : i < 220 ? 80.0f / 3.6f : i < 580 ? 15.0f : 0.0f;
        r.game_time = 10 * 3600 + i;
        r.speed_limit = 60.0f / 3.6f;
        out << simulation::tape_line(r) << "\r\n";
    }
    std::ofstream journal(tape::journal_path(file), std::ios::binary);
    journal << "\xEF\xBB\xBF" << "время;с_начала;событие;скорость_кмч;км;сигнал;до_сигнала_м;воздух;поезда_с_DLL;кран\r\n"
            << "10:00:00;0.02;начало;0.00;;CLEAR_1;900;реалистичный;-;II\r\n";
    return file;
}

struct Post {
    std::map<std::uint32_t, std::vector<net::v2::TapeAnswer>> answers;
    std::vector<std::string> log;
    [[nodiscard]] net::v2::TapeAnswer last(const std::uint32_t user) const {
        const auto it = answers.find(user);
        return it == answers.end() || it->second.empty() ? net::v2::TapeAnswer{} : it->second.back();
    }
};

// The whole of it, each piece when the one before was answered.
void hand_in(server::TapeDesk& desk, Post& post, const std::uint32_t user, const std::string& nick, const std::uint32_t tape, const std::string& bytes, const double now) {
    std::uint64_t at = 0;
    for (int k = 0; k < 10000; ++k) {
        desk.part(user, at == 0 ? nick : std::string(), at == 0 ? 2001 : 0, {.tape = tape, .total = bytes.size(), .offset = at, .data = bytes.substr(at, 1000)}, now);
        const auto answer = post.last(user);
        if (answer.tape != tape || answer.state != State::go_on || answer.next <= at) return;
        at = answer.next;
    }
}

void archives(const fs::path& scratch) {
    const auto file = write_tape(scratch / "game", "2026.12.30_10_00_00_vl80t");
    check(tape::archive_name(file) == "2026.12.30_10_00_00_vl80t_trainlog.zip", "the archive's name by the tape's");
    std::string error;
    const auto zip = scratch / tape::archive_name(file);
    check(tape::pack_tape(file, zip, error) && error.empty() && tape::is_archive(zip), "a tape packed: " + error);
    const auto out = tape::unpack_tape(zip, scratch / "out", error);
    check(out && read(*out) == read(file) && read(tape::journal_path(*out)) == read(tape::journal_path(file)), "the tape and its journal there and back: " + error);
    // Without a journal: the tape alone.
    fs::copy_file(file, scratch / "alone_trainlog_rts.txt");
    check(tape::pack_tape(scratch / "alone_trainlog_rts.txt", scratch / "alone.zip", error) && tape::unpack_tape(scratch / "alone.zip", scratch / "alone", error) &&
              !fs::exists(scratch / "alone" / "alone_trainlog_openrts.csv"),
          "a tape without a journal: " + error);
    check(!tape::pack_tape(scratch / "none_trainlog_rts.txt", scratch / "none.zip", error) && !error.empty(), "no tape: not packed, and why");
    // An archive of somebody else's: names that lead out of the folder, no tape.
    {
        core::ZipWriter evil(scratch / "evil.zip");
        (void)evil.add("../evil_trainlog_rts.txt", "x", {});
        (void)evil.add("C:/evil_trainlog_rts.txt", "x", {});
        (void)evil.add("..\\evil_trainlog_rts.txt", "x", {});
        check(evil.finish(), "the made archive");
    }
    error.clear();
    check(!tape::unpack_tape(scratch / "evil.zip", scratch / "deep" / "evil", error) && !error.empty(), "names that lead elsewhere are not taken");
    check(!fs::exists(scratch / "deep" / "evil_trainlog_rts.txt") && !fs::exists(scratch / "evil_trainlog_rts.txt"), "nothing written elsewhere");
    std::ofstream(scratch / "junk.zip", std::ios::binary) << "not a zip at all";
    error.clear();
    check(!tape::unpack_tape(scratch / "junk.zip", scratch / "junk", error) && !error.empty(), "no zip: nothing, and why");
}

void reports(const fs::path& scratch) {
    const auto file = write_tape(scratch / "reports", "2026.12.30_11_00_00_chs7");
    std::string error;
    const auto report = tape::decode_tape(file, tape::parse_rules("{}").rules, error);
    check(report.has_value(), "a report: " + error);
    if (!report) return;
    check(report->journal && report->violations >= 1 && report->begun == 10 * 3600 && report->ended == 10 * 3600 + 599 && std::abs(report->top_speed - 80.0) < 0.1,
          "its figures: " + tape::report_figures(*report) + "; " + tape::report_verdict(*report));
    check(std::any_of(report->findings.begin(), report->findings.end(),
                      [](const tape::ReportFinding& f) { return f.weight == tape::Severity::violation && f.clock == 10 * 3600 + 200 && !f.rule.empty() && !f.value.empty(); }),
          "the overspeed among its findings, with its time");
    tape::TapeReport back;
    check(tape::report_from(tape::report_text(*report), back).empty() && tape::report_text(back) == tape::report_text(*report), "the report as its text, there and back");
    check(back.findings.size() == report->findings.size() && back.tape == report->tape && back.stops == report->stops, "its parts there and back");
    check(!tape::report_from("[1, 2]", back).empty() && !tape::report_from("{ tape:", back).empty(), "what is no report is told so");
    check(tape::report_from("{ top: 1e30, findings: [ [ 7, 'x', 3 ], 4, [ 9, 1e12, 1, 2, 3, 4 ] ] }", back).empty() && back.findings.size() <= 1, "nonsense in it is held in bounds");
    check(!tape::decode_tape(scratch / "nothing_trainlog_rts.txt", {}, error) && !error.empty(), "no tape: no report, and why");
}

void desks(const fs::path& scratch) {
    const auto file = write_tape(scratch / "driver", "2026.12.30_12_00_00_vl10u");
    std::string error;
    check(tape::pack_tape(file, scratch / "driver.zip", error), "packed: " + error);
    const auto bytes = read(scratch / "driver.zip");
    const auto folder = scratch / "tapes";
    Post post;
    const auto send = [&](const std::uint32_t user, const net::v2::TapeAnswer& a) { post.answers[user].push_back(a); };
    const auto log = [&](const std::string& line) { post.log.push_back(line); };
    {
        server::TapeDesk desk(folder, scratch / "no-rules.json5", send, log);
        hand_in(desk, post, 1, "Маши:нист", 1, bytes, 0.0);
        check(post.last(1).state == State::taken, "the whole of it taken");
        desk.wait();
        desk.step();
        check(post.last(1).state == State::decoded && desk.entries().size() == 1, "decoded: " + post.last(1).text.substr(0, 200));
        tape::TapeReport told;
        check(tape::report_from(post.last(1).text, told).empty() && told.violations >= 1, "its driver told what was found");
        if (!desk.entries().empty()) {
            const auto& e = desk.entries().front();
            check(e.driver == "Маши:нист" && e.train_number == 2001 && e.file == "2026.12.30_12_00_00_vl10u_Маши_нист_trainlog.zip", "the entry: " + e.file);
            check(read(folder / tape::from_utf8(e.file)) == bytes, "the zip kept as it came");
            check(server::tape_text(desk, e.id).find(e.file) != std::string::npos && server::tapes_text(desk).find("2001") != std::string::npos, "the console's lines");
        }
        // Again: the same report, no copy.
        hand_in(desk, post, 1, "Маши:нист", 2, bytes, 10.0);
        desk.wait();
        desk.step();
        check(post.last(1).tape == 2 && post.last(1).state == State::decoded && desk.entries().size() == 1, "handed in twice: one entry");

        // Refused: off, too long, empty, no tape, no line on it; nothing kept.
        desk.take(false);
        hand_in(desk, post, 2, "B", 1, bytes, 20.0);
        check(post.last(2).state == State::refused && !post.last(2).text.empty(), "refused when off");
        desk.take(true);
        desk.part(2, "B", 0, {.tape = 2, .total = tape::archive_most + 1, .data = "x"}, 21.0);
        check(post.last(2).tape == 2 && post.last(2).state == State::refused, "refused when too long");
        hand_in(desk, post, 2, "B", 3, "not a zip at all, though of some length", 22.0);
        desk.wait();
        desk.step();
        check(post.last(2).tape == 3 && post.last(2).state == State::refused, "refused when no zip");

        // A piece twice, one ahead: told where to go on from. Left half way: dropped.
        desk.part(3, "C", 0, {.tape = 1, .total = 3000, .data = std::string(1000, 'a')}, 30.0);
        desk.part(3, "", 0, {.tape = 1, .total = 3000, .offset = 2000, .data = std::string(1000, 'c')}, 30.0);
        check(post.last(3).state == State::go_on && post.last(3).next == 1000, "a piece ahead: from where it is wanted");
        desk.user_left(3);
        const auto before = post.answers[3].size();
        desk.part(3, "", 0, {.tape = 1, .total = 3000, .offset = 1000, .data = std::string(1000, 'b')}, 31.0);
        check(post.answers[3].size() == before, "pieces of one dropped: not answered");
        // Many in an hour; an hour later again.
        for (std::uint32_t k = 1; k <= server::TapeDesk::player_hour_most; ++k) desk.part(4, "D", 0, {.tape = k, .total = 3000, .data = "x"}, 100.0);
        check(post.last(4).state == State::go_on, "so many in an hour are taken");
        desk.part(4, "D", 0, {.tape = 90, .total = 3000, .data = "x"}, 101.0);
        check(post.last(4).tape == 90 && post.last(4).state == State::refused, "one more is not");
        desk.part(4, "D", 0, {.tape = 91, .total = 3000, .data = "x"}, 3800.0);
        check(post.last(4).tape == 91 && post.last(4).state == State::go_on, "an hour later it is");
        // Closed with one just handed in: still decoded.
        const auto second = write_tape(scratch / "driver", "2026.12.30_13_00_00_vl10u");
        check(tape::pack_tape(second, scratch / "second.zip", error), "packed: " + error);
        hand_in(desk, post, 1, "Маши:нист", 3, read(scratch / "second.zip"), 3900.0);
    }
    check(post.last(1).tape == 3 && post.last(1).state == State::decoded, "the server closed: the tape that came is decoded still");
    std::size_t zips = 0, others = 0;
    for (const auto& f : fs::directory_iterator(folder)) {
        const auto name = tape::utf8(f.path().filename());
        if (name.ends_with(".zip")) ++zips;
        else if (!name.ends_with(".report.json5")) ++others, std::cerr << "left: " << name << '\n';
    }
    check(zips == 2 && others == 0, "two zips, nothing left of the rest");
    // The next server lists them.
    std::ofstream(folder / "7.part", std::ios::binary) << "half";
    server::TapeDesk next(folder, {}, send, log);
    check(next.entries().size() == 2 && next.entries().front().driver == "Маши:нист" && next.entries().front().report.violations >= 1 && !fs::exists(folder / "7.part"),
          "the next server lists them; the pieces left are removed");
}

// The tapes named in OPENRTS_TAPE_FILES (";" between) packed and decoded: how long, how large.
void real_tapes(const fs::path& scratch) {
    const char* named = std::getenv("OPENRTS_TAPE_FILES");
    if (!named) return;
    std::string rest = named;
    for (std::size_t at = 0; at < rest.size();) {
        const auto end = (std::min)(rest.find(';', at), rest.size());
        const auto file = tape::from_utf8(rest.substr(at, end - at));
        at = end + 1;
        const auto began = std::chrono::steady_clock::now();
        std::string error;
        const auto zip = scratch / tape::archive_name(file);
        check(tape::pack_tape(file, zip, error), error);
        const auto packed = std::chrono::steady_clock::now();
        const auto out = tape::unpack_tape(zip, scratch / "real", error);
        check(out.has_value(), error);
        if (!out) continue;
        const auto unpacked = std::chrono::steady_clock::now();
        const auto report = tape::decode_tape(*out, tape::load_rules({}).rules, error);
        check(report.has_value(), error);
        if (!report) continue;
        const auto ms = [](const auto a, const auto b) { return std::chrono::duration_cast<std::chrono::milliseconds>(b - a).count(); };
        std::cout << tape::utf8(file.filename()) << ": zip " << fs::file_size(zip) / 1024 << " KB, packed " << ms(began, packed) << " ms, unpacked " << ms(packed, unpacked)
                  << " ms, decoded " << ms(unpacked, std::chrono::steady_clock::now()) << " ms; " << tape::report_figures(*report) << "; " << tape::report_verdict(*report)
                  << "; findings told " << report->findings.size() << ", the report " << tape::report_text(*report).size() / 1024 << " KB\n";
    }
}

} // namespace

int main() {
    ui::set_ui_language(ui::UiLanguage::russian);
    const auto scratch = tests::test_temp_folder("openrts_tape_desk_test");
    std::error_code error;
    fs::remove_all(scratch, error);
    fs::create_directories(scratch);
    archives(scratch);
    reports(scratch);
    desks(scratch);
    real_tapes(scratch);
    fs::remove_all(scratch, error);
    if (failures == 0) std::cout << "the drivers' tapes: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
