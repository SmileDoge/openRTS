// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The server the АРМ runs itself for a hump yard's seat of the trainer (arm/src/local_server.cpp): what it reads of the
// server's output, the command line, no server beside the program, one that does not come up. With a game folder two at
// once on Uspensk_RTS: a port and a folder each, this computer alone heard, a command answered, a train put before the
// hump, nothing left running after them. "<openrts-server> [<game folder>]"; without the program its parts alone.

#include "local_server.hpp"

#include <openrts/core/core.hpp>
#include <openrts/ui/text.hpp>

#include "test_temp.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <shellapi.h>
#endif

namespace {

using namespace openrts;
namespace fs = std::filesystem;
using State = dispatch::LocalServer::State;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (ok) return;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    ++failures;
}

void output() {
    arm::PipedOutput said;
    said.take("journal: x\r\nlistening on port 7\r\npo");
    check(!said.port(), "half a line is no port");
    said.take("rt: 49321\r\n12:00:00 a line of the journal\r\n> trains\r\n1 a train\r\n");
    check(said.port() == 49321, "the port, its line in two pieces");
    check(said.take_answers().empty(), "an answer that has not ended");
    said.take("2 another\r\n<\r\n12:00:01 the journal\r\n> nothing\r\n<\r\n> last\r\n  a\r\n  b\r\n<\r\n");
    const auto answers = said.take_answers();
    check(answers == std::vector<std::string>{"1 a train\n2 another", "", "  a\n  b"}, "three answers, in turn, the journal's lines none of them");
    check(said.take_answers().empty(), "each once");
    arm::PipedOutput failed;
    failed.take("loading\n" + std::string(ui::tr("error: ")) + "no such route\nstopped\n");
    check(!failed.port() && failed.why() == "no such route", "why it did not come up: " + failed.why());
    arm::PipedOutput strange;
    strange.take("something else\n\n");
    check(strange.why() == "something else", "no error told: its last words");
}

// What a program reads back of its command line.
void arguments() {
    const std::vector<std::string> given{"C:\\a b\\openrts-server.exe", "--root", "E:\\", "E:\\a b\\", "a\"b", "a\\\"b", "", "Успенская горка", "x\\\\"};
    const auto line = arm::command_line(given);
#ifdef _WIN32
    std::wstring wide(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, line.c_str(), -1, nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, line.c_str(), -1, wide.data(), static_cast<int>(wide.size()));
    int count = 0;
    auto** const parts = CommandLineToArgvW(wide.c_str(), &count);
    std::vector<std::string> read;
    for (int i = 0; parts && i < count; ++i) {
        std::string text(static_cast<std::size_t>(WideCharToMultiByte(CP_UTF8, 0, parts[i], -1, nullptr, 0, nullptr, nullptr)), '\0');
        WideCharToMultiByte(CP_UTF8, 0, parts[i], -1, text.data(), static_cast<int>(text.size()), nullptr, nullptr);
        text.pop_back();
        read.push_back(std::move(text));
    }
    LocalFree(parts);
    check(read == given, "the arguments come through as they are: " + line);
#endif
}

void beside(const fs::path& temp) {
    const auto put = [](const fs::path& file) {
        fs::create_directories(file.parent_path());
        std::ofstream(file) << "x";
    };
    const auto arm = temp / "build" / "arm" / "Release";
    fs::create_directories(arm);
    check(arm::server_program(arm).empty(), "no server anywhere");
    put(temp / "build" / "server" / "Release" / "openrts-server.exe");
    check(arm::server_program(arm) == temp / "build" / "server" / "Release" / "openrts-server.exe", "a build's tree");
    put(arm / "openrts-server.exe");
    check(arm::server_program(arm) == arm / "openrts-server.exe", "beside the program first");
    arm::LocalServer none({}, temp, "a route", temp / "none");
    check(none.state() == State::failed && !none.error().empty() && none.process() == 0, "no server beside: said in words");
}

bool wait_for(const std::function<bool()>& what, const double seconds) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (!what()) {
        if (std::chrono::steady_clock::now() > until) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return true;
}

#ifdef _WIN32
bool runs(const std::uint32_t process) {
    const HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, process);
    if (!h) return false;
    const bool alive = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
    CloseHandle(h);
    return alive;
}

// The addresses a process listens on.
std::vector<std::uint32_t> listens_on(const std::uint32_t process) {
    DWORD size = 0;
    GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0);
    std::vector<char> bytes(size + 4096);
    size = static_cast<DWORD>(bytes.size());
    std::vector<std::uint32_t> out;
    if (GetExtendedTcpTable(bytes.data(), &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0) != NO_ERROR) return out;
    const auto* table = reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(bytes.data());
    for (DWORD i = 0; i < table->dwNumEntries; ++i)
        if (table->table[i].dwOwningPid == process) out.push_back(table->table[i].dwLocalAddr);
    return out;
}

void no_route(const fs::path& program, const fs::path& temp) {
    fs::create_directories(temp / "game" / "ROUTES");
    arm::LocalServer server(program, temp / "game", "no such route", temp / "data");
    check(server.process() != 0, "it started: " + server.error());
    check(wait_for([&] { return server.state() != State::loading; }, 60.0) && server.state() == State::failed, "a route that is not there: it does not come up");
    check(server.error().find("no such route") != std::string::npos, "... and its own words say why: " + server.error());
}

void two(const fs::path& program, const fs::path& game, const fs::path& temp) {
    const std::string route = "Uspensk_RTS";
    if (!fs::is_directory(game / "ROUTES" / route)) {
        std::printf("no %s there: two servers at once skipped\n", route.c_str());
        return;
    }
    std::uint32_t first = 0, second = 0, third = 0;
    {
        arm::LocalServer a(program, game, route, temp / "data"), b(program, game, route, temp / "data");
        first = a.process(), second = b.process();
        check(wait_for([&] { return a.state() != State::loading && b.state() != State::loading; }, 180.0), "both are up in time");
        check(a.state() == State::up && b.state() == State::up, "both are up: " + a.error() + " " + b.error());
        check(a.address() != b.address() && a.address().starts_with("127.0.0.1:"), "a port each: " + a.address() + ", " + b.address());
        for (const auto process : {first, second}) {
            const auto on = listens_on(process);
            check(!on.empty() && std::all_of(on.begin(), on.end(), [](const std::uint32_t address) { return address == htonl(INADDR_LOOPBACK); }), "this computer alone is listened to");
        }
        check(fs::exists(temp / "data" / "server_logs") && fs::exists(temp / "data-2" / "server_logs"), "a folder each");
        // The hump, and a train there once the consists are read.
        a.command("signalling hump");
        std::vector<std::string> answers;
        const auto answer = [&] {
            check(wait_for([&] { answers = a.take_answers(); return !answers.empty(); }, 30.0), "an answer comes");
            return answers.empty() ? std::string() : answers.front();
        };
        const auto humps = answer();
        if (humps.find("50, 51") == std::string::npos) {
            std::printf("no pack of corrections beside the server: %s\n", humps.c_str());
        } else {
            for (int i = 0; i < 600; ++i) {
                a.command("signalling hump consists");
                if (answer().starts_with("  ")) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }
            a.command("signalling hump train Успенская 51");
            const auto put = answer();
            check(put.find("51") != std::string::npos && put.find("Г1") != std::string::npos, "a train before the hump: " + put);
            a.command("trains");
            check(answer().find("TRAFFIC") != std::string::npos, "... the server's: " + (answers.empty() ? "" : answers.front()));
        }
        // One dropped while it loads goes at once.
        arm::LocalServer dropped(program, game, route, temp / "data");
        third = dropped.process();
        check(dropped.state() == State::loading, "it still loads");
    }
    for (const auto process : {first, second, third}) check(process != 0 && wait_for([&] { return !runs(process); }, 5.0), "nothing is left running");
    check(!fs::exists(temp / "data" / "in-use"), "the folder is free again");
}
#endif

} // namespace

int main(int argc, char** argv) {
    core::Utf8CommandLine command_line(argc, argv);
    core::utf8_console();
    const auto path = [](const char* text) { return fs::path(std::u8string(reinterpret_cast<const char8_t*>(text))); };
    const auto temp = openrts::tests::test_temp_folder("openrts_arm_local_server_test");
    output();
    arguments();
    beside(temp);
#ifdef _WIN32
    if (argc > 1) no_route(path(argv[1]), temp);
    if (argc > 2) two(path(argv[1]), path(argv[2]), temp);
#endif
    std::error_code ignored;
    fs::remove_all(temp, ignored);
    std::printf("the trainer's own server: %s\n", failures ? "FAILED" : "ok");
    return failures == 0 ? 0 : 1;
}
