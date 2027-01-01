// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// The server behind a hump yard's seat of the trainer (docs/native-signalling-implementation.md, "The hump"): cars are
// humped by the server's physics alone, so this program runs openrts-server.exe itself, hidden, for this computer only
// (--local --piped, server/src/main.cpp), on a free port and with a data folder of its own. It is stopped with this
// object, and by the system when this program is gone without that (a job that kills its processes as it is closed).

#include <openrts/dispatch/workplace.hpp>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openrts::arm {

// What a server run with --piped prints, as it comes.
class PipedOutput {
public:
    void take(std::string_view bytes);
    [[nodiscard]] std::optional<std::uint16_t> port() const { return port_; } // once it is up
    // The answers to the commands, in turn, each whole.
    [[nodiscard]] std::vector<std::string> take_answers() { return std::exchange(answers_, {}); }
    // Why it did not come up: its error, else the last thing it said.
    [[nodiscard]] std::string why() const { return error_.empty() ? last_ : error_; }

private:
    void line(const std::string& text);

    std::string rest_; // of a line not ended yet
    std::optional<std::uint16_t> port_;
    std::optional<std::string> answer_; // the one being given
    std::vector<std::string> answers_;
    std::string error_, last_;
};

// The arguments as one Windows command line: what the program started reads back is them.
[[nodiscard]] std::string command_line(const std::vector<std::string>& arguments);

// openrts-server.exe beside this program, or where a build's tree has it; empty: none.
[[nodiscard]] std::filesystem::path server_program(const std::filesystem::path& beside);

class LocalServer final : public dispatch::LocalServer {
public:
    // `data`: the folder for the server's files; a second server at once takes one beside it.
    LocalServer(const std::filesystem::path& program, const std::filesystem::path& root, const std::string& route, const std::filesystem::path& data);
    ~LocalServer() override;
    LocalServer(const LocalServer&) = delete;
    LocalServer& operator=(const LocalServer&) = delete;

    [[nodiscard]] State state() override;
    [[nodiscard]] std::string error() const override { return error_; }
    [[nodiscard]] std::string address() const override { return address_; }
    void command(const std::string& line) override;
    [[nodiscard]] std::vector<std::string> take_answers() override;
    [[nodiscard]] std::uint32_t process() const; // its number in the system; 0: it did not start

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    State state_ = State::loading;
    std::string error_, address_;
};

} // namespace openrts::arm
