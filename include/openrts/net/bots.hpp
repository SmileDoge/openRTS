#pragma once

// Headless players over the real protocol and sockets, and a slow link
// between clients and a server (docs/net-protocol-v2.md item 16, step 1):
// the measure of each step of the network's rework. `openrts-bots` runs
// them against a server; `openrts.net_bots` against one on the loopback.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <openrts/net/connection.hpp>

namespace openrts::net {

// A TCP relay that holds every byte a while each way: `delay_ms` plus up to
// `jitter_ms` (never out of order), at most `bytes_per_second` (0: no cap).
// TCP loses nothing, so a bad link shows as delays, jitter and stalls.
class LinkProxy {
public:
    struct Options {
        std::string target;        // the server, host:port
        int delay_ms = 0;
        int jitter_ms = 0;
        std::size_t bytes_per_second = 0;
        bool local = true;         // listens on 127.0.0.1 alone
        std::uint16_t port = 0;    // 0: any free one
    };
    LinkProxy();
    ~LinkProxy();
    LinkProxy(const LinkProxy&) = delete;
    LinkProxy& operator=(const LinkProxy&) = delete;
    // Listens; false and `error` when it cannot.
    bool start(const Options& options, std::string& error);
    [[nodiscard]] std::uint16_t port() const noexcept;
    // Connections relayed since the start, bytes each way.
    [[nodiscard]] std::size_t connections() const noexcept;
    [[nodiscard]] std::uint64_t bytes_up() const noexcept;
    [[nodiscard]] std::uint64_t bytes_down() const noexcept;
    void stop();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

struct BotOptions {
    std::string address;         // the server (or a LinkProxy), host:port
    std::string prefix = "bot";  // nicks: prefix and a number from 1
    std::size_t count = 1;
    Protocol protocol = Protocol::automatic;
    int timeout_ms = 10000;      // each login's
};

struct BotReport {
    std::size_t logged_in{};  // logged in and not gone
    std::size_t protocol2{};  // of them by protocol 2
    std::size_t in_world{};   // have taken the world
    std::size_t gone{};       // lost the connection after the login
    std::size_t failed{};     // could not log in
    double ping_median_ms = -1.0; // the bots' last round trips (protocol 2)
    double ping_worst_ms = -1.0;
    std::size_t structures{};     // train structures held, all bots together
    std::uint64_t packages{};     // RTS packages received, all bots together
    std::uint64_t messages{};     // protocol 2's own messages received
    std::vector<std::string> problems; // the first few, "botN: what"
};

// Bots that log in (protocol 2 by default), come in without a train (an
// openRTS server lets an openRTS player watch), take the world and keep
// reading: they answer pings, keep the trains' structures, ask again for
// those a digest says they lack, as the game's client does.
class BotSwarm {
public:
    explicit BotSwarm(BotOptions options);
    ~BotSwarm();
    BotSwarm(const BotSwarm&) = delete;
    BotSwarm& operator=(const BotSwarm&) = delete;
    // Logs every bot in, each from its own thread; returns when all have
    // logged in or failed.
    void start();
    // Reads what came for every bot and answers; call often (every 10 to
    // 50 ms).
    void step();
    [[nodiscard]] BotReport report() const;
    void stop();

private:
    struct Bot;
    BotOptions options_;
    std::vector<std::unique_ptr<Bot>> bots_;
};

} // namespace openrts::net
