#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <openrts/net/v2/codec.hpp>
#include <openrts/net/v2/ids.hpp>

// Protocol v2's messages (docs/net.md, "Protocol v2"; the plan in
// docs/net-protocol-v2.md). Step 1 has the session (hello, welcome, refuse,
// bye, ping, pong), the legacy envelope that carries the packages not yet
// moved to messages of their own, and the trains' structure with its
// version. Field numbers are for good: a field is added under a new number,
// never renumbered or reused.
namespace openrts::net::v2 {

// The protocol revisions this build speaks: the hello offers the range, the
// server takes the newest both speak or refuses with its own range.
inline constexpr std::uint32_t revision = 1;
inline constexpr std::uint32_t oldest_revision = 1;

enum class MessageType : std::uint32_t {
    hello = 1,   // client -> server, first
    welcome = 2, // server -> client: taken in
    refuse = 3,  // server -> client: not taken in, why; then the end
    bye = 4,     // either way: the end, why (kicked, the server stops, …)
    ping = 5,    // either way, every 2 s
    pong = 6,
    legacy = 7, // an RTS-format package (net/packages.hpp) in an envelope
    train_structure = 16, // server -> clients: a train's cars, with a version
    train_gone = 17,      // server -> clients: a train is no more
    structure_digest = 18, // server -> clients: every train's version, every 5 s
    structure_ask = 19,    // client -> server: send these trains' structure again
    radio_call = 20,       // both ways: a call on the radio (RadioCall)
};

[[nodiscard]] std::string_view message_name(std::uint32_t type) noexcept;

enum class Role : std::uint8_t { player = 0, console = 1 };

struct Hello {
    std::uint32_t oldest = oldest_revision;
    std::uint32_t newest = revision;
    std::string program; // "openRTS 0.72.0": for the journal
    std::string nick;    // UTF-8, 1 to 15 characters
    Role role = Role::player;
    std::string password; // a dispatcher console from another computer
    std::vector<std::string> features;
};

struct Welcome {
    std::uint32_t revision = v2::revision;
    std::string program;
    std::uint64_t user{};      // the server's number for this user
    std::string route;         // the route id, lower case
    std::string description;   // route title, "Сценарий: …", "Сезон: …"
    std::uint8_t season{};
    std::uint8_t weather{};
    std::array<std::uint32_t, 4> counts{}; // junctions, signals, substations, sections
    std::uint64_t largest_frame = 0;       // the largest frame the server takes
};

enum class RefuseReason : std::uint32_t {
    other = 0,
    revision = 1,       // no revision in common
    not_a_hello = 2,    // the first message was not a hello
    bad_nick = 3,       // empty or longer than 15 characters
    nick_busy = 4,
    not_admitted = 5,   // the server takes no new players
    full = 6,           // all places taken
    wrong_password = 7, // a dispatcher console's password
    consoles_off = 8,   // the server takes no consoles
    not_a_dispatcher = 9,
    broken = 10,        // a message that does not read
};

struct Refuse {
    RefuseReason reason = RefuseReason::other;
    std::string text; // the server's words for its journal
    std::uint32_t oldest = 0, newest = 0; // the server's revisions
};

enum class ByeReason : std::uint32_t {
    other = 0,
    kicked = 1,
    flooding = 2,
    server_stops = 3,
    taken_over = 4, // the same nick logged in again elsewhere
    timed_out = 5,  // nothing heard for too long
    broken = 6,     // a message that does not read
};

struct Bye {
    ByeReason reason = ByeReason::other;
    std::string text;
};

// The sender's steady clock in microseconds; the pong sends it back with the
// answering side's own, so each side has the round trip (and step 2 the
// clock's offset).
struct Ping {
    std::uint64_t sequence{};
    std::uint64_t sent_us{};
};

struct Pong {
    std::uint64_t sequence{};
    std::uint64_t sent_us{};
    std::uint64_t answered_us{};
};

// An RTS-format package (u16 id, its body as net/play.hpp writes it).
struct Legacy {
    std::uint16_t id{};
    ByteView body;
};

// A train's cars as the server has them, front first. The version grows by
// one at each change of the train's structure (a coupling, a cut, a car
// turned, cars added or taken off) and is never given twice to one train.
// `uid` is the car's RTS uid, while RTS-format packages address cars by it.
struct StructureCar {
    CarId id = CarId::none;
    std::uint32_t uid{};
    bool flipped = false;
};

struct TrainStructure {
    TrainId train = TrainId::none;
    std::uint64_t version{};
    std::vector<StructureCar> cars;
};

struct TrainGone {
    TrainId train = TrainId::none;
    std::uint64_t version{}; // its last
};

struct StructureDigest {
    std::vector<TrainId> trains;
    std::vector<std::uint64_t> versions; // by train
};

struct StructureAsk {
    std::vector<TrainId> trains;
};

// A call on the train radio (2026-12-13; docs/net.md, "The radio call"): an
// action of its own, not a sound at each talk (testers: a call tone at every
// key press would fill the air with beeps). The client sends it bare; the
// server fills in who calls and from which train, sends it to those who
// would hear his voice (the voice's rules: a dispatcher's radio zone, the
// players' distance; net/voice.hpp) with how they hear it, and back to the
// caller with `echo` and how many it reached. The channel and the addressee
// are for the train radio's fuller model (closed channels, the shunting
// radio within a station, a call to one dispatcher): the server takes the
// train channel alone so far, a call to one nick goes to him alone.
enum class RadioChannel : std::uint32_t {
    train = 0, // the train radio's channel: the trains and the dispatchers (all there is so far)
};

struct RadioCall {
    std::uint64_t caller{};  // the server's user id (none from a client)
    std::string nick;        // the caller's (the server's)
    bool dispatcher = false; // the caller is a dispatcher's console
    std::uint32_t train{};   // the server's train the caller is in, 0 none
    std::uint32_t number{};  // its number as the players know it, 0 none
    std::string train_name;  // its name, when it has one
    RadioChannel channel = RadioChannel::train;
    std::string to;          // one addressee's nick; empty: everyone within reach
    // How this listener hears it (the server's, as the voice: 0..1), and the
    // caller's distance from him (m; 0xFFFFFFFF none: a dispatcher, unknown).
    float gain = 1.0f;
    float signal = 1.0f;
    std::uint32_t distance = 0xFFFFFFFFu;
    bool echo = false;       // the caller's own call back to him
    std::uint32_t heard{};   // with `echo`: how many it reached
};

// A caller's calls: one every radio_call_interval s at most, the server
// drops the rest; the client offers the next one a second later still
// (RTS's call tone is 4.3 s long).
inline constexpr double radio_call_interval = 4.0;

[[nodiscard]] Bytes encode(const Hello& m);
[[nodiscard]] Bytes encode(const Welcome& m);
[[nodiscard]] Bytes encode(const Refuse& m);
[[nodiscard]] Bytes encode(const Bye& m);
[[nodiscard]] Bytes encode(const Ping& m);
[[nodiscard]] Bytes encode(const Pong& m);
[[nodiscard]] Bytes encode(const Legacy& m);
[[nodiscard]] Bytes encode(const TrainStructure& m);
[[nodiscard]] Bytes encode(const TrainGone& m);
[[nodiscard]] Bytes encode(const StructureDigest& m);
[[nodiscard]] Bytes encode(const StructureAsk& m);
[[nodiscard]] Bytes encode(const RadioCall& m);

[[nodiscard]] std::optional<Hello> decode_hello(ByteView body);
[[nodiscard]] std::optional<Welcome> decode_welcome(ByteView body);
[[nodiscard]] std::optional<Refuse> decode_refuse(ByteView body);
[[nodiscard]] std::optional<Bye> decode_bye(ByteView body);
[[nodiscard]] std::optional<Ping> decode_ping(ByteView body);
[[nodiscard]] std::optional<Pong> decode_pong(ByteView body);
[[nodiscard]] std::optional<Legacy> decode_legacy(ByteView body);
[[nodiscard]] std::optional<TrainStructure> decode_train_structure(ByteView body);
[[nodiscard]] std::optional<TrainGone> decode_train_gone(ByteView body);
[[nodiscard]] std::optional<StructureDigest> decode_structure_digest(ByteView body);
[[nodiscard]] std::optional<StructureAsk> decode_structure_ask(ByteView body);
[[nodiscard]] std::optional<RadioCall> decode_radio_call(ByteView body);

// A whole frame of a message (frames.hpp).
template <class M>
[[nodiscard]] Bytes frame_of(MessageType type, const M& message);

// The newest revision both ranges hold, 0 when none.
[[nodiscard]] constexpr std::uint32_t common_revision(const std::uint32_t oldest_a, const std::uint32_t newest_a, const std::uint32_t oldest_b,
                                                      const std::uint32_t newest_b) noexcept {
    const auto high = newest_a < newest_b ? newest_a : newest_b;
    const auto low = oldest_a > oldest_b ? oldest_a : oldest_b;
    return high >= low ? high : 0;
}

} // namespace openrts::net::v2

#include <openrts/net/v2/frames.hpp>

namespace openrts::net::v2 {

template <class M>
Bytes frame_of(const MessageType type, const M& message) {
    return make_frame(static_cast<std::uint32_t>(type), encode(message));
}

} // namespace openrts::net::v2
