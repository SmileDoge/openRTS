#pragma once

// The signalling as the map's author sees it (docs/native-signalling-implementation.md, "The map's author"): the stations
// of a line with their routes counted, and the questions openRTS has to him, a line each: where it found something it
// cannot tell by the track and the signals alone, what it takes it for, and the answers to choose from. No question stops
// anything: the line is built as openRTS takes it, and an answer is kept as an edit of the map's signalling.json5
// (signalling_file.hpp, AuthorEdits) or is a change of the map itself (a signal's letter, a track's label), which the map
// editor makes.
//
// The words of the interlocking («секция», «враждебность») are not used here.

#include <openrts/signalling/route_line.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace openrts::signalling {

// What an answer does.
struct Answer {
    enum class Kind : std::uint8_t {
        letter,       // the signal gets a letter (`text`): the map's own data
        number,       // the track gets a number (`text`): a label on the map
        function,     // the signal is for this (`function`; none: for nothing)
        block,        // the stretch's block (`block`)
        one_way,      // its tracks run one way each (`on`), or either
        keep_edit,    // the author's edit stands, over what openRTS derives now
        drop_edit,    // it goes: what openRTS derives counts
        leave,        // as it is; not asked again
    };
    Kind kind = Kind::leave;
    std::string text;
    std::optional<SignalKind> function;
    BlockType block = BlockType::ab3;
    bool on = false;
    friend bool operator==(const Answer&, const Answer&) = default;
};
[[nodiscard]] std::string answer_text(const Answer& answer); // on its button, in the interface's language
[[nodiscard]] std::string function_text(std::optional<SignalKind> function); // «выходной»
[[nodiscard]] std::string block_text(BlockType block);                       // «автоблокировка, три огня»

struct Question {
    enum class Kind : std::uint8_t {
        // The map has changed under an edit of the author's.
        function_conflict, signal_gone, block_conflict, one_way_conflict, stretch_gone,
        station_no_tracks, // a station by its platforms, none of whose tracks has a number: it is not interlocked
        signal_unnamed,   // a mast with no letter
        signal_unknown,   // a letter openRTS cannot read a purpose from
        signal_nowhere,   // no route leads from it
        track_unnumbered, // trains are received onto a track with no number
        border_open,      // the station ends with no entry signal
        block_unknown,    // nothing on the stretch says how its trains are kept apart
        one_way,          // its masts stand one way on each track
        routes_left_out,  // more ways between two signals than are kept
    };
    Kind kind = Kind::signal_unnamed;
    std::string key;   // for AuthorEdits::hidden_doubts: the same on every build of the same map
    std::string place; // the station's name, or the stretch's
    StationId station = StationId::none; // whose list it is in; a stretch's: none
    StretchId stretch = StretchId::none;
    std::string name;  // the signal's letter, the track's name; may be empty
    std::int32_t signal = -1;        // RouteTrack::signals
    std::optional<SignalKey> object; // the signal's
    // Where: a TDB vector node and metres along it; 0: nowhere.
    std::uint32_t node = 0;
    double offset = 0.0;
    double length = 0.0;             // a track's
    std::size_t count = 0;           // the routes left out
    std::optional<SignalKind> set, was, now; // a conflict's: what the author set, over what, what openRTS derives now
    std::vector<Answer> answers;     // the first is the one proposed
    [[nodiscard]] bool conflict() const noexcept { return kind <= Kind::stretch_gone; }
};
[[nodiscard]] const char* question_word(Question::Kind kind); // "signal_unnamed", for the keys and the MCP
// `line`: null where none could be built (RouteLineResult::questions).
[[nodiscard]] std::string question_text(const Question& question, const RouteLine* line);
[[nodiscard]] inline std::string question_text(const Question& question, const RouteLine& line) { return question_text(question, &line); }

// Of the stations none of whose tracks has a number (`binding`: null, of all of them): a platform's track each, the number
// proposed the platform's own where that is one. They are among questions(); alone where a whole map has no numbered track
// and no line comes of it.
[[nodiscard]] std::vector<Question> trackless_stations(const RouteTrack& track, const RouteStations& stations, const RouteBinding* binding);
// Every question of the line but the hidden ones, station by station along the line, each station's conflicts first.
// `hidden`: how many are hidden.
[[nodiscard]] std::vector<Question> questions(const RouteLine& line, const AuthorEdits& edits, std::size_t* hidden = nullptr);
// The answer put into the edits. False: it is not theirs to keep (a letter, a number: the map's own data).
bool take_answer(AuthorEdits& edits, const Question& question, const Answer& answer, const RouteLine& line);

struct StationSummary {
    StationId id = StationId::none; // none: a place with no track
    std::string name;
    std::size_t receptions = 0, departures = 0, shunting = 0;
    std::size_t left_out = 0;  // routes found and not kept
    std::size_t questions = 0;
    [[nodiscard]] std::size_t routes() const noexcept { return receptions + departures + shunting; }
};
// Along the line.
[[nodiscard]] std::vector<StationSummary> station_summaries(const RouteLine& line, const std::vector<Question>& questions);

// What of the author's edits is not taken on this map, a line each, for the ones who run it (a server's journal).
[[nodiscard]] std::vector<std::string> author_notes(const RouteLine& line);

// The designation, its origin: for a signal's fields in the map editor.
struct SignalNature {
    std::int32_t signal = -1;          // RouteTrack::signals
    SignalId id = SignalId::none;      // in the interlocking; none: left out of it
    std::string letter;
    std::optional<SignalKind> function, derived;
    bool by_hand = false, conflict = false;
    StationId station = StationId::none;
    StretchId stretch = StretchId::none;
};
[[nodiscard]] std::optional<SignalNature> signal_nature(const RouteLine& line, const SignalKey& key);

// An edit of the author's set, or taken off (none): what openRTS derives is written beside it.
void set_function(AuthorEdits& edits, const SignalKey& key, std::optional<SignalKind> derived, const std::optional<std::vector<SignalKind>>& functions);
void set_block(AuthorEdits& edits, const RouteLine& line, StretchId stretch, std::optional<BlockType> block);
void set_one_way(AuthorEdits& edits, const RouteLine& line, StretchId stretch, std::optional<bool> one_way);

} // namespace openrts::signalling
