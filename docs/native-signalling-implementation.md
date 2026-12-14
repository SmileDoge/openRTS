# Native signalling: the implementation plan

Status: the plan (2026-12-13), not started. It turns `native-signalling.md`
(what and why) into modules, files, interfaces, data and stages with their
acceptance criteria. Its inputs: the code as it is (surveyed 2026-12-13,
"What the code has" below) and the research of 2026-12-13 (real CIS
interlocking, other simulators, RTS assets, station diagrams, national
systems, Japanese dispatching), consolidated with its contradictions and 63
recommendations outside the repo. Where the research corrected the first
plan, this plan follows the correction and says so (`native-signalling.md`
is corrected with it). The pictures of every screen are in
`images/signalling/` ("The user's side").

Defaults marked **(default)** stand until the user decides otherwise; the
open choices are listed at the end. The user's review of 2026-12-13
(lasting train ids, route instances, the tick's order, safe failures,
extensible indications, confirmation tokens, replication's numbering, no
dependency cycles) is folded in; it refines the architecture and adds no
function to the first version.

## Terms

The words the code, the interface and `tr()` use, one meaning each:

- **Section** (секция): a detection section, bounded by joints; occupied or
  free as a whole. Kinds: track, switch, block, diamond.
- **Joint** (изостык): a section boundary: at a signal (not at logical
  heads), at a switch's fouling point (its clearance on each branch), at a
  stretch border, or placed by the author.
- **Route** (маршрут): from a start signal to an end, its sections in order,
  its switches with positions, its flank switches, its approach.
- **Approach** (участок приближения): the sections before a start signal
  that make a cancel timed; by the CIS rules, per signal kind: an entry
  signal's is one block section on AB-3 and two on AB-4 (research A §2.4).
  One definition for approach locking, the bell and the rules.
- **Preliminary / full locking** (предварительное / полное замыкание): how a
  route is locked, by its approach being free or occupied when it locks.
- **Auto working** (автодействие): a set route stays set and opens again
  after each train; a manual cancel ends it. A property of the
  interlocking. *Correction:* the first plan used the word for "a route that
  asks for itself when its approach is occupied"; that is automatic route
  setting.
- **Automatic route setting** (автоустановка, PRC): a client of the command
  API that asks for routes by a plan or by trains approaching. Never part of
  the interlocking.
- **AUTO / MANUAL** (АВТО / РУЧН): whether automatic route setting works on
  a district (or a throat) in one direction.
- **District** (район управления): the objects one controller commands.
  **Park** (парк): a group of a station's tracks for viewing. *Correction:*
  the first plan mixed them; a ДСП opens a park to see it and commands his
  district.
- **Responsible command** (ответственная команда): a dangerous command
  (artificial release, auxiliary switch throw, invitation, auxiliary
  direction change, opening a closed track): confirmed twice, with a
  reason, counted, logged.
- **Invitation** (пригласительный): as a route (an invitation route) or as
  a command on a signal; lit only while the ДСП holds it (in МПЦ the route
  prepared, the directive given, then ПКМ, the right mouse button, held
  until the train's head has passed the signal; the dispatcher among the
  testers, 2026-12-13), no timer.
- **Variant route** (вариантный): chosen by a "through" point. **Compound
  route** (составной): a chain of routes set as one.
- **Train plan** (план поезда): stops, tracks, times, order and holds; drawn
  as a train's line on the graph.

## What the code has (2026-12-13)

Short, with the places the plan changes. Line numbers as of 2026-12-13.

- **Topology.** `formats/track_database.hpp` (TDB nodes and items),
  `simulation/track_network.hpp` (`TrackNetwork`, `JunctionState` with
  `selected`, `occupied`, `reservations`, `clearance`; `throw_junction`
  instant; `take_wanted_switches`), `simulation/track_traveller.hpp`
  (`TrackTraveller::leave` writes junction state from the train's step).
  Identities: a junction or vector node is its TDB node index, items their
  TrItemId. **No section identity anywhere.**
- **Occupancy.** Private to `SignalSystem::Impl` (`signals.cpp`, rebuilt from
  every train's extent in `update`), duplicated by `GameServer::Impl::extent`.
- **RTS signals.** `simulation/signals.hpp` (`SignalSystem`: sigscr VM, heads,
  server units from `.rtsdb`, holds, overrides; `update` on a 0.05 s step).
- **The interlocking today** lives inside `server/src/game_server.cpp`
  (8 460 lines): `HeldRoute`, the `routes` map keyed by train id (free routes
  by an id offset), `locked` junction set, `leg_blocked` (checks with
  reasons), `fit_to_occupancy` (sections recut at signals on every check),
  `release_route` and `releasing` (approach locking: 180 s, 60 s, 4 s, the
  firm and quick parts of 2026-12-10), `waiting_routes`, `step_segments`
  (`.rtsdb` segments), `open_signals`/`close_signals` (a manual RTS unit set
  open; sigscr lights it). Routes come from five places: by signal names,
  the map's request (`preview_route`), free routes, RTS's hand route 0x4619,
  `.rtsdb` segments.
- **Release** frees a junction once the train's rear is 30 m past it: not
  section by section.
- **Consoles.** Text commands in `server/src/console.cpp` (`route`,
  `junction`, `signal`, `segment`); console messages in `net/play.hpp`
  (`ConsoleRouteAsk`/`Answer`, `ConsoleWaitingRoute`, …); the viewer's
  `TrackControl` (geographic map, menus), `ConsolePanel`; `trackmap::TrackMap`
  is geographic only. Every console is equal: no district, no role.
  Refusals are free text plus a code 0/1/2.
- **Tick.** `GameServer::tick`: own trains, consoles' broadcast, wanted
  switches, segments, waiting routes, release, releasing timers, signals on
  a 0.05 s accumulator with real `dt` (trains use `dt × speed`), unit and
  head diffs, the approach bell. Single-threaded.
- **Editor.** `editor::Host` (docking, Edit/Play), `UndoStack`, `field_ui`
  (reflection-driven inspector), `scene` components; the track and signal
  stages (4, 5 of `editor.md`) not built.
- **Tests.** `signal_test`, `server_test` (`switch_track`, `throat_track`
  fixtures; `map_routes`, `section_hold`, `station_segments`, `approach_bell`,
  Kuban `content`), `track_test`, `path_test`; tools `signal-check`,
  `track-check`, `path-check`.

The gaps the plan closes: no section model; global junction state written
from the train's step (against "State ownership" 6 in `net-protocol-v2.md`);
two reservation systems (AI paths and server routes); instant switches and
ad hoc locks; no route table, conflicts or flank protection; release not by
sections; signals opened through RTS units; real-time signal step against
game-time trains; consoles without schematic, districts or roles.

## Modules

| Module | Target | Depends on | What it holds |
|---|---|---|---|
| `core/` | `openrts_ids` (new, INTERFACE, headers only) | — | the lasting 64-bit ids: `TrainId`, `CarId` (moved from `net/v2/ids.hpp`, which keeps aliases), `IdCounter` |
| `signalling/api/` (new) | `openrts_signalling_api` (INTERFACE, headers only) | ids | what readers and producers outside need: `Interval`, `TrainExtent`, `WorldKey`, the read interface `SignallingView` and its values (`SignalAhead`, `CabReading`, `LitLights`, `Permission`, `Speed`, displays, data items) |
| `signalling/` (new) | `openrts_signalling` | core, formats, simulation, signalling_api | the infrastructure model, occupancy, the interlocking, the native rules and their engine, the derivation, the read side's adapters (`rts_view`, `native_view`); headless, no ImGui, no network |
| `diagram/` (new) | `openrts_diagram` (layout), `openrts_diagram_ui` (drawing, with the UI) | core, signalling (data only); ui, imgui for drawing | the station diagram's layout builder and its edits; drawing a layout with live state into an ImGui draw list |
| `simulation/` | `openrts_simulation` | + signalling_api | stays: `TrackNetwork`, trains, RTS `SignalSystem` (RTS mode); loses the writes of junction state from the train's step; its readers (КЛУБ, traffic, the electronic map) read through `SignallingView`; trains give their `TrainExtent`s |
| `trainplugin/` | `openrts_trainplugin` | + signalling_api | the DLLs' aspects through `SignallingView` |
| `server/` | `openrts_server` | + signalling | hosts one `signalling::World`; commands in, changes out; roles |
| `net/` | `openrts_net` | + ids | protocol v2 messages for signalling (`net/v2/signalling.hpp`), plain fields and ids; it never links `openrts_signalling` |
| `dispatch/` (new) | `openrts_dispatch` | net, ui, imgui (no backend), trackmap, audio, diagram_ui | the consoles' windows and their client side: today's console (Track control, the console panel, players, chat, voice, the radio call, the bell) moved out of `viewer/src/`, then the native windows; hosted by two programs |
| `arm/` (new) | `openrts-arm` | dispatch, imgui_gl | the АРМ as a program of its own: no 3D, no trains simulated, no models; only the consoles, drawn by OpenGL, no WebGPU ("A program of its own") |
| `viewer/` | — | + dispatch | hosts the same windows: the dispatcher through the game client, as now (`--mp-console`) |
| `editor/` | `openrts_editor` | + signalling, diagram_ui | the signal and topology editors as editor windows |
| `tools/signalling-check/` (new) | `openrts-signalling` | signalling, diagram | derivation reports, golden numbers, layouts to PNG, scripted interlocking runs |

*Why a module of its own and not `simulation/interlocking`:* the server,
the viewer (single player runs the same server core), the editor, the tools
and the tests all link it; `simulation` already has 44 sources; the
interlocking has its own owner and phase ("State ownership"), which a
separate library makes visible. *Why the diagram apart from `trackmap`:*
`trackmap` draws the real geometry from above; the diagram is a computed
schematic; the server's window and the editor need either.

**No cycles.** The links go one way:

```
openrts_ids ─┬─> openrts_net ──────────────────────────────┐
             └─> openrts_signalling_api ─> openrts_simulation ─> openrts_signalling ─┬─> openrts_server
                         │                       │                                    ├─> viewer, editor, tools
                         └─> openrts_trainplugin ┘                                    └─> openrts_diagram ─> openrts_diagram_ui ─> openrts_dispatch ─> viewer, openrts-arm
```

`simulation` and `trainplugin` know signalling only through the abstract
`SignallingView` and the plain types of `openrts_signalling_api`; the
adapters that implement it (`rts_view` over `SignalSystem`, `native_view`
over `World`) live in `openrts_signalling`, above `simulation`, and are
handed down by the server or the viewer at start. Nothing below
`openrts_signalling` links it. *Checked:* a test (`openrts.deps`) reads
CMake's `--graphviz` output of the configure and fails on any cycle and on
a link from `openrts_simulation`, `openrts_trainplugin` or `openrts_net` to
`openrts_signalling` or `openrts_diagram`.

## Data

### Files

- **`signalling.json5`**, in the route's mod (authored): the mode
  (`rts` or `openrts`), the rules' variant, the sources' prints
  (`base`: sha1 of the TDB, the world files, sigcfg), and **only the
  author's edits**, each with `was` (the derived value it replaced). The
  diagram's edits, the districts, the parks, the stations' names and
  numbers live here too.
- **`signalling.derived.json5`**, written by the derivation into the user's
  cache (never in the mod): every derived value with `from` (which rule or
  data gave it) and `doubts`. The author sees it; the game never needs it
  (it derives again if the prints differ).
- **The rules' templates**, `signalling/data/cis/*.json5`, embedded in the
  binary at build time (a `cmake/embed_data.cmake` beside
  `embed_shaders.cmake`) and overridable by a mod file of the same name.
- **A personal layout** (a dispatcher's own diagram edits) in the user's
  profile, keyed by route and station.

A derived value that changed under an edit whose `was` no longer matches is
a conflict in the report, never silently overwritten (research B: TSW's and
Zusi's lesson).

### Keys (what an edit names)

Edits and saved state name objects by keys that survive a rebuild:
- a signal: world tile + world object UiD, and a print of its place (node,
  offset, facing) to notice a moved object;
- a switch: its number (from the CIS rule or the author), stored once with
  its junction's place;
- a track: its number from a track label, `.rtsdb`, platforms or generated;
- a route: its ends' names + its switches' keys with positions;
- a station: its name (normalised: case, Latin look-alikes to Cyrillic).
Plus a station's topology hash, to tell "rebuilt the same" from "changed".

Run-time ids (`SectionId`, `RouteId`, …) are dense indices given by the
build, stable for one build of one route; they go on the wire, keys go in
files. Two kinds of ids are not indices:
- **`TrainId`**, the lasting 64-bit train id of protocol v2
  (`core/ids.hpp`), in every interface that names a train; never a 32-bit
  number.
- **`RouteInstanceId`**, 64-bit, given once per setting of a route and never
  again in a world's life (an `IdCounter`, kept in saves). `RouteId` names a
  route of the table (its definition); a `RouteInstanceId` names one setting
  of it, from its request to its end. Setting the same route again, or auto
  working locking it again after a train, makes a new instance; the
  instances of one auto working run share a `series` (the first instance's
  id).

### The infrastructure (immutable after a build)

`include/openrts/signalling/infrastructure.hpp`:

```cpp
namespace openrts::signalling {

enum class SectionId : std::uint32_t {};
enum class SwitchId  : std::uint32_t {};
enum class SignalId  : std::uint32_t {};
enum class RouteId   : std::uint32_t {};
enum class StationId : std::uint16_t {};
enum class StretchId : std::uint16_t {};
enum class DistrictId: std::uint16_t {};
enum class ParkId    : std::uint16_t {};

struct Interval { std::uint32_t node; float from_m, to_m; };   // on a TDB vector node

enum class JointKind : std::uint8_t { signal, fouling, stretch_border, authored };
struct Joint { simulation::TrackLocation at; JointKind kind;
                bool out_of_gauge{}; };        // негабаритный: drawn red (from the sections, or by the author)

enum class SectionKind : std::uint8_t { track, switch_area, block, diamond };
struct Section {
    SectionId id; std::string name;            // "9-11СП", "3П", "1П" (block: "1П-2")
    SectionKind kind;
    std::vector<Interval> intervals;
    std::vector<SwitchId> switches;
    StationId station{}; StretchId stretch{}; DistrictId district{};
    AlsCoding als;                              // coded or not, carrier
    bool out_of_gauge_with_neighbours{};        // негабаритная
};

struct Switch {
    SwitchId id; std::uint32_t junction_node; std::string number;
    float throw_s;                              // per switch; settings give the default
    std::optional<std::uint16_t> pair;          // paired group, thrown in turn
    std::array<SectionId, 1> section;
    bool movable_frog = false;                  // optional, set by the author only: the label reads "N/NС"
};

enum class Function : std::uint16_t {          // a set: a mast may be several
    entry = 1, exit = 2, route = 4, block = 8, shunting = 16,
    protection = 32, repeater = 64, distant = 128, barrier = 256 };
struct Lens { char letter; char index; Colour colour; glm::vec3 model_pos; LensKind kind; };
struct SignalPoint {
    SignalId id; WorldKey key; simulation::TrackLocation at;
    std::string name;                           // литера; generated ones marked
    std::uint16_t functions;
    std::vector<Lens> lenses;                   // all the shape's heads, merged by place
    std::vector<Indicator> indicators;          // route indicators, invitation lamp
    StationId station{}; StretchId stretch{};
    std::uint16_t rules;                        // index into the rule tables
};

enum class RouteKind : std::uint8_t { train, shunting, invitation };
enum class RouteClass: std::uint8_t { reception, departure, through, transfer, shunting };
struct SwitchSetting { SwitchId sw; bool minus; };
struct RouteEnd { enum Kind : std::uint8_t { signal, track_stop, no_switch_section,
                  dead_end, siding, clear_out } kind; SignalId signal{}; SectionId section{}; };
struct Route {
    RouteId id; RouteKey key; std::string name;  // "Н-3П", "Ч1-ЧД"
    RouteKind kind; RouteClass cls;
    SignalId start; RouteEnd end;
    std::vector<SectionId> sections;            // in order
    std::vector<SwitchSetting> switches;
    std::vector<SwitchSetting> flank;           // derived (the Zusi rule), editable
    std::vector<SectionId> approach;
    std::vector<SectionId> out_of_gauge;        // must be free, not locked
    SpeedClass speed; std::uint32_t length_m;
    bool variant{}, wrong_track{}, through_allowed{}, auto_working_allowed{},
         invitation_allowed{};
    char indicator{};                           // the route indicator's sign
};

struct Station  { StationId id; std::string name; std::string esr;
                  std::vector<SignalId> border; std::vector<Track> tracks;
                  std::vector<ParkId> parks; };
struct Track    { std::string number; std::vector<SectionId> sections;
                  std::uint32_t useful_m; ParkId park{}; };
struct Park     { ParkId id; StationId station; std::string name; };
struct District { DistrictId id; std::string name; std::vector<StationId> stations;
                  /* plus explicit sections/switches for split stations */ };
enum class Block : std::uint8_t { ab3, ab4, pab, also, none };
struct Stretch  { StretchId id; StationId a, b; std::vector<StretchTrack> tracks; };
struct StretchTrack { Block block; bool two_way; std::vector<SectionId> blocks;
                      std::vector<SignalId> signals_ab, signals_ba; };

struct Infrastructure {
    std::vector<Joint> joints; std::vector<Section> sections; std::vector<Switch> switches;
    std::vector<SignalPoint> signals; std::vector<Route> routes;
    std::vector<Station> stations; std::vector<Park> parks;
    std::vector<District> districts; std::vector<Stretch> stretches;
    Csr<RouteId, RouteId> conflicts;            // shared section, switch against, opposing
    Csr<SectionId, RouteId> routes_by_section;
    Csr<SwitchId, RouteId> routes_by_switch;
    Csr<NodeId, SectionId> sections_by_node;    // occupancy lookup
    Dependencies depends;                       // object -> dependent signals (the engine)
    std::uint64_t hash;                         // of everything above; checked at login
};
}
```

### The run-time state

`include/openrts/signalling/state.hpp`; owned by `World`, written only in
its phase:

```cpp
enum class RouteInstanceId : std::uint64_t { none = 0 };
enum class Occupancy : std::uint8_t { free, occupied, unknown };
struct SectionState {
    std::uint32_t rev;                          // grows with every change of it
    Occupancy occupancy; RouteInstanceId locked_by{}; bool lock_forward{};
    float release_left_s{};                     // timed release running
    bool blocked{}, closed{}, false_occupancy_mark{};
};
enum class Position : std::uint8_t { plus, minus, moving, lost };
struct SwitchState {
    std::uint32_t rev;
    Position position; bool target_minus{}; float moving_left_s{};
    RouteInstanceId locked_by{}; bool blocked{}, local{}, run_through{};
};
enum class Phase : std::uint8_t { requested, waiting, locked_preliminary, locked_full,
    throwing, open, closed_by_train, releasing, cancelling, ended, refused };
struct RouteInstance {
    RouteInstanceId instance; RouteId route; RouteInstanceId series{};
    std::uint32_t rev;
    Phase phase; Reason why; Actor by; std::uint64_t command;
    float timer_s{}; bool auto_working{}; TrainId train{};
};
struct SignalState { std::uint32_t rev; Indication shown; std::uint16_t row;
                     double recheck_at{}; bool unsettled{}; bool rule_failed{}; };
struct StretchState { std::uint32_t rev; bool forward; bool changing{}; std::uint8_t consent{}; }; // per stretch track
struct State {
    std::uint64_t epoch;                        // this world's build and start (replication)
    std::uint64_t seq;                          // the tick's number, +1 per published tick
    std::vector<SectionState> sections; std::vector<SwitchState> switches;
    std::vector<SignalState> signals; std::vector<StretchState> stretches;
    std::vector<RouteInstance> routes;          // the live instances, sorted by instance id
    Counters responsible;                       // per station and kind
};
```

`rev` grows with every change of its object: the confirmation tokens and the
journal name the revisions they saw. `false_occupancy_mark` is a field in
reserve (faults later). "No data" is the client's state, never the
server's.

**Unknown occupancy is occupied, and more.** A section is `unknown` when
the server cannot say: a player's train whose position has not come for
longer than the extrapolation allows (5 s today), a train's extent off the
graph, the first tick after a world loads before the trains are placed. An
`unknown` section counts as occupied for every check (no route locks
through it, no signal protecting it permits, no ALS code is sent over it);
it never frees a route's sections by sectional release (the release waits
for a known free); a timed release over it does not run out. It turns
`free` only on a fresh extent that does not cover it.

## Interfaces

### Commands and replies

`include/openrts/signalling/commands.hpp`. One API for the ДСП, the ДНЦ, the
automation, the text console, the editor's MCP and the tests:

```cpp
struct Actor { std::uint32_t user; std::uint64_t session; Role role;
               std::vector<DistrictId> districts; };
enum class Role : std::uint8_t { dsp, dnc, admin, automation, server };

struct SetRoute    { SignalId start; RouteEnd end; std::vector<SectionId> via;
                     RouteKind kind; bool queue_if_waiting = true; };
struct CancelRoute { RouteInstanceId instance; };
struct ArtificialRelease { std::vector<SectionId> sections; };      // responsible
struct ThrowSwitch { SwitchId sw; bool minus; bool auxiliary = false; }; // aux: responsible
struct Block       { ObjectRef object; bool on; };                   // signal, switch, section
struct Invitation  { SignalId signal; bool held; };   // responsible; lit while held: the client repeats it, a missed beat puts it out
struct ChangeDirection { StretchId stretch; std::uint8_t track; bool auxiliary = false; }; // the sending ДСП
struct GiveConsent { StretchId stretch; std::uint8_t track; bool on; };        // the receiving ДСП
struct CloseTrack  { SectionId section; bool closed; };              // opening: responsible
struct SetAutoWorking { RouteInstanceId instance; bool on; };   // off: its whole series
struct SetAutomation  { DistrictId district; bool odd; bool automatic; }; // AUTO/MANUAL
struct Handover    { DistrictId district; std::uint32_t to_user; Role to_role; bool when_free; };
struct Reopen      { SignalId signal; };

using CommandBody = std::variant<SetRoute, CancelRoute, ArtificialRelease, ThrowSwitch,
    Block, Invitation, ChangeDirection, GiveConsent, CloseTrack, SetAutoWorking, SetAutomation,
    Handover, Reopen>;
struct Command {
    std::uint64_t id; Actor actor; CommandBody body;
    std::string reason;                          // required for responsible ones
    std::uint64_t confirm{};                     // the token of the first confirmation
    std::uint64_t seen_seq{};                    // the state the sender saw (for the journal)
};

enum class Outcome : std::uint8_t { done, queued, waiting, refused, needs_confirmation };
struct Reason { ReasonCode code; ObjectRef subject; ObjectRef by; float eta_s = -1; };
struct Reply  { std::uint64_t command; Outcome outcome; std::vector<Reason> reasons;
                std::uint64_t confirm_token{}; RouteInstanceId instance{}; };
```

`ReasonCode` is one dictionary (`signalling/reasons.hpp`), each code a
Russian `tr()` string with its objects: «враждебный маршрут %s через %s»,
«стрелка %s замкнута маршрутом %s», «секция %s занята (поезд %s)», «ждёт
направления перегона %s», «пропускает поезд %s», «нет пути из %s в %s»,
«не ваш район: %s (управляет %s)», … The consoles, the journal and the
tests show the same words.

**Late commands.** A command names the instance it acts on, never "the
route from this signal". A cancel (or an auto working off) for an instance
that has ended is refused «маршрут уже закончился» and the reply names the
live instance of the same series, if auto working made one, so the console
offers to cancel that one: a cancel late by a tick never cancels the route
set after it. Turning auto working off acts on the whole series. Commands
are applied in the tick they arrive, in a stable order (the tick received,
then the command id).

**Responsible commands** go in two steps. The first `Command` (no token)
changes nothing: the server checks it as if to execute it, and replies
`needs_confirmation` with what will happen and a token. The token is a
random 64-bit number held **on the server** in a table with:
- the user and his login session (`Actor::user`, `Actor::session`);
- the command: its kind and a hash of all its arguments;
- the infrastructure's hash and the revisions (`rev`) of every object the
  command touches, as the check saw them;
- an expiry (30 s) and "used".

The second `Command` carries the token and the reason. It is executed only
if the token exists, is unused, not expired, was given to the same user in
the same session for a command with the same kind and arguments, and the
infrastructure's hash is the same; then **every condition is checked again
on the current state**, and the actor's role and district too. If a
touched object's revision changed since the token (a section occupied, a
route set over it), the server does not execute: it replies
`needs_confirmation` again with a new token and the new consequences
(«состояние изменилось — подтвердите заново»). A token is single use and
dies with its session. The counter grows and the journal records (actor,
reason, the revisions seen, the outcome) only on execution.

### The interlocking

`include/openrts/signalling/interlocking.hpp`:

```cpp
struct Settings {
    float switch_throw_s = 1.0f;     // (default) the user, 2026-12-13; "realistic": 3 / 6 paired
    float cancel_free_s = 4.0f, cancel_train_s = 180.0f, cancel_shunting_s = 60.0f;
    float invitation_beat_s = 0.5f;  // the client's hold repeats; none for that long: out
    float manual_set_timeout_s = 0;  // 0: the manual queue keeps requests (default); 40: real
    bool  sectional_release = true;  // the two-stage criterion
    std::uint16_t max_routes_per_signal = 64;
};

struct Preview { std::vector<Route> candidates; std::vector<Reason> blocking; };

class Interlocking {
public:
    Interlocking(const Infrastructure&, const Settings&);
    Preview preview(const SetRoute&, const State&) const;          // no change; any thread
    void apply(std::span<const Command>, const OccupancySnapshot&,
               State&, ChangeLog&, std::vector<Reply>&);           // serial phase
    void step(double dt_game, const OccupancySnapshot&, State&, ChangeLog&); // timers
};
```

A route's life, each step a function with its test:
1. **Request** (`SetRoute`): candidates from the table by start, end and
   via; none: refused «нет пути». Several: the main one unless a via picks.
2. **Check** (`check_route`): sections free of other routes and in the
   direction; switches free or right and not blocked; flank switches
   settable; out-of-gauge sections free; no conflicting route set; the
   stretch's direction; occupancy by kind (train: free to the end;
   shunting: may be occupied beyond the first section; invitation: the
   receiving track may be occupied). Something will free: `waiting` with
   the reasons and an estimate; never possible: `refused`.
3. **Lock** (`lock_route`), all resources at once or none: `preliminary` if
   the approach is free, `full` if occupied.
4. **Throw** each switch not in place, in its time; paired groups in turn;
   while moving the switch is `moving` (no control). The route waits.
5. **Open**: the start signal permitted. Losing a condition (a section
   ahead occupied on a train route, a switch losing control) closes it; the
   route stays locked. A closed signal does not open again by itself
   (except under auto working); `Reopen` opens it.
6. **Closed by the train**: a train route's signal closes as the head
   passes; a shunting signal as the tail passes (research A §2.5).
7. **Sectional release**, two-stage: a section frees once the train has
   occupied it **and** the next one, and then left it; in the route's order;
   a flickering section does not free early.
8. **Ended** when the last section frees. Under auto working the route locks
   again at once as a **new instance** of the same series; the old
   instance's id is never reused.

**Cancel** (`CancelRoute`): approach free → after `cancel_free_s`; approach
occupied → `cancel_train_s` / `cancel_shunting_s`; **interrupted** if the
section beyond the signal becomes occupied (the train passed the signal);
across districts, each district's part by its own controller.
**Artificial release** of sections: prepared, then executed as a group,
timed as a cancel, interrupted by opening a signal over them.

### Occupancy

`include/openrts/signalling/occupancy.hpp`:

```cpp
struct TrainExtent { TrainId train; std::vector<Interval> intervals;
                     bool certain = true; };    // false: its sections become unknown
class OccupancyBuilder {
public:
    explicit OccupancyBuilder(const Infrastructure&);
    // From the trains' extents as they stood at the end of the trains' phase.
    void build(std::span<const TrainExtent>, State&, ChangeLog&) const;
};
```

It replaces `SignalSystem`'s private occupancy and `GameServer::Impl::extent`.
The trains' phase writes nothing global: it produces `TrainExtent`s (and
junction passes as commands, below).

### The rules and the engine

`include/openrts/signalling/rules.hpp`:

```cpp
// In openrts_signalling_api (the readers need them):
enum class Permission : std::uint8_t { stop, stop_permissive, on_sight, proceed };
struct Speed { std::uint16_t kmh = 0xFFFF; std::uint8_t cls = 0; };  // 0xFFFF: no limit
struct SpeedRange { Speed low, high; };
// A display beside the lamps: a route indicator, a digital board, a speed
// indicator, an arrow, a text. Kinds grow without changing the struct.
enum class DisplayKind : std::uint8_t { route_letter, route_number, speed_digits,
                                        arrow, text /* more later */ };
struct Display { std::uint8_t slot; DisplayKind kind; bool flashing;
                 std::uint32_t number; std::string text; };
// Cab signalling: the system (ALSN today; others later), its code and carrier.
struct CabCode { std::uint16_t system; std::uint16_t code; std::uint16_t carrier; };
// Data for onboard systems that the lamps do not carry (a target speed and
// distance, a gradient, a track condition, a telegram): typed items under
// keys a system registers. CIS uses none in the first version.
struct DataItem { std::uint16_t key; std::variant<std::int64_t, double, std::string,
                  std::vector<std::byte>> value; };

// In openrts_signalling (rules.hpp):
struct NextSignal { Permission permission; Speed speed; SpeedRange range;
                    float distance_m; bool failed, diverging; };
struct Situation {
    std::uint16_t contract = 1;         // the version of this struct a rule was written for
    std::uint16_t functions;
    std::optional<RouteView> route;     // kind, class, permitted, diverging, wrong track,
                                        // speed and its length, indicators, end
    bool approach_occupied;
    std::uint8_t free_blocks;           // capped: 2 on AB-3, 3 on AB-4
    NextSignal next_main, next_any;
    bool stretch_forward; bool invitation; std::uint32_t lamp_faults;
    std::span<const DataItem> extra;    // inputs of other systems (none for CIS now)
};
struct Indication {
    Permission permission; Speed speed_here; SpeedRange next_range;
    std::uint32_t lit, flashing;        // bit per lens
    small_vector<Display, 2> displays;  // route indicators, digital boards
    small_vector<CabCode, 1> cab;       // the codes for the sections before it
    small_vector<DataItem, 0> data;     // for onboard systems (none for CIS now)
    std::uint8_t rts_aspect;            // SIGASP for the DLLs and the ЭК, derived
    std::uint16_t row;                  // the row that matched, for "why"
    double recheck_at = 0;              // a timer (flashing phase, an invitation's hold beat)
};
class Rules { public: virtual ~Rules() = default;
    virtual Indication evaluate(const SignalPoint&, const Situation&) const = 0; };
std::unique_ptr<Rules> cis_rules(const RuleTables&);           // rows: first match wins
```

*Why so:* route indicators (letters, numbers), digital boards, speed
indicators, other cab systems and data to onboard equipment are new
`DisplayKind`s, `CabCode` systems and `DataItem` keys, not new fields; a
rule declares what it reads and writes, the contract version tells old
rules from new. ETCS, ATC and other systems are **not** built now; the
first version fills `displays` with CIS route indicators, `cab` with ALSN
codes and leaves `data` and `extra` empty.

The CIS tables are rows `condition → lenses, meaning, speed, ALS code`, per
template: `cis.entry`, `cis.exit`, `cis.route`, `cis.block.ab3`,
`cis.block.ab4`, `cis.shunting`, `cis.repeater`, `cis.barrier`, with ALSO
and strip variants. A mast without a lens a row needs falls back by ИСИ and
reports it. The RTS aspect is derived from (meaning, ALS code); a row that
disagrees is a diagnostic. A ДСП's command is an input of a rule
(`invitation`, blocked), never an overwrite of the output (Open Rails's
"force stop" broke its neighbours).

`include/openrts/signalling/engine.hpp`:

```cpp
class SignalEngine {
public:
    SignalEngine(const Infrastructure&, const Rules&);
    void mark(const ChangeLog&);        // the reverse index: changes -> dirty signals
    // Rounds over an unchanging snapshot: dirty signals evaluated (in parallel
    // when a pool is given), applied in ascending id; at most max_rounds.
    void run(const State& snapshot, State&, ChangeLog&, JobPool* = nullptr);
};
```

Wake-ups only on a change of state (section free ↔ occupied, locked ↔
released, a switch's position, a route's phase, a neighbour's summary that
the signal reads, a timer from a min-heap of `(tick, id)`), never on
geometry.

**Failing safe.** The rule for every failure: a signal never keeps or
shows a permissive indication that a completed, successful evaluation did
not give in this tick's final round. So:
- **No convergence:** the signals still dirty after `max_rounds` show their
  most restrictive indication (`stop`, lamps by the rules' stop row, no
  cab code, RTS aspect STOP), marked `unsettled`; they are evaluated again
  next tick; the neighbours that read them see `stop` (which may settle
  them); a diagnostic «светофор колеблется» once a minute per signal.
- **A rule fails** (a C++ table reaching no row, a Luau error or
  exception): that signal shows `stop` as above, marked `rule_failed`, with
  the error in the journal; after 3 failures in a minute its rules are
  switched off until the file is reloaded (it stays at `stop`; the
  interlocking still works and an invitation stays possible).
- **A rule over its budget** (Luau: instructions and time per evaluation):
  stopped, treated as a failure. The engine itself has no tick budget for
  safety: every dirty signal is evaluated every tick (C++ tables are cheap);
  the work limit per tick (stage 1) applies to commands, never to
  recomputing signals.
- **Unknown occupancy:** as occupied (above), so the rules see a closed
  section ahead.

### The world and its phase

`include/openrts/signalling/world.hpp`, the one object the server holds:

```cpp
class World {
public:
    static std::unique_ptr<World> build(const BuildInput&, Report&);  // derive + edits
    const Infrastructure& infrastructure() const;
    const State& state() const;                     // the published snapshot
    void submit(Command);                           // queued; applied next tick
    Preview preview(const SetRoute&) const;
    // The serial phase of the tick, after the trains' phase (below).
    void tick(double dt_game, std::span<const TrainExtent>, TickOutput&);
};
struct TickOutput { ChangeLog changes; std::vector<Reply> replies;
                    std::vector<JournalEntry> journal; };
```

`World::tick` runs after the trains have moved in this tick, in this
order:
1. **Occupancy** from this tick's `TrainExtent`s (`OccupancyBuilder`): the
   newest positions.
2. **Progress**: what the trains and the time did to the set routes, on
   that occupancy: signals closed behind heads (and tails), sectional
   release, switches moving, the timers (cancel, release), an invitation
   whose hold stopped.
3. **Commands**, in the stable order, each checked and applied on the state
   after 1 and 2: a route's check sees the occupancy the trains have just
   made and the sections just released; commands that arrived during the
   tick wait for this point.
4. **Signals** in rounds (the engine), on the state after 3.
5. **Derived**: ALS codes by section, point devices.
6. **Publish**: the snapshot (double-buffered) with `seq + 1` and the sorted
   change list.

The trains of the next tick read the snapshot published here: a train
never sees a half-made state, and a signal that closes in step 2 or 4 is
seen closed by every train the next tick. The change list is sorted by
(kind, id) and is both the engine's dirty input and protocol v2's
replication.

### The read side

`include/openrts/signalling/view.hpp`, the one interface every reader uses
(eight readers take RTS heads directly today):

```cpp
class SignallingView {
public:
    virtual ~SignallingView() = default;
    virtual void ahead(TrainId train, float max_m, std::vector<SignalAhead>&) const = 0;
    virtual CabReading cab(TrainId train) const = 0;          // CabCode, data items, why none
    virtual void lights(WorldKey, LitLights&) const = 0;      // what to draw on a mast
    virtual void events(TrainId train, std::vector<PointEvent>&) const = 0;
};
std::unique_ptr<SignallingView> rts_view(const simulation::SignalSystem&);
std::unique_ptr<SignallingView> native_view(const World&);
```

`SignalAhead` carries distance, permission, speed, displays, the RTS aspect
and the signal's id; a signal marked `unsettled` or `rule_failed` reads as
`stop`. Readers moved onto it: `SignalSystem::ahead/positions` users
(look-ahead, SPAD), `trainplugin/dll_world.cpp`, `simulation/klub.cpp`,
`electronic_map`, `traffic`, `viewer/signal_view.cpp`, `trackmap`, the 0x460C
sender. In RTS mode `CabReading` comes from the aspect as КЛУБ does now
(from stage 2a the code of the section the train is on); the train logic
decides what it does with it (the user's craft).

### The derivation

`include/openrts/signalling/derive.hpp`, a pipeline of pure steps, each with
its report lines:

1. prints of the sources (TDB, world, sigcfg, `.rtsdb`, labels);
2. masts from the world's Signal objects: lenses from **all** the shape's
   SIGNAL_HEADs merged by place (3 cm in x and y, 12 cm in z), named
   Y1, Y2, W1…; multi-colour lenses; strips; indicators from attached
   objects with `T_Head_Route_*` fonts; invitation posts joined to the mast;
   logical heads (Always, Stop, `_Back`, `T_Route`) dropped; ALSO boards as
   block points without lights; type names' alphabets normalised;
3. links of heads to TDB items and directions;
4. stations, tracks, parks from the track labels (a per-route pattern with
   groups station, track, park), `.rtsdb`, an alias table; «%…» (САУТ) and
   «о.п.» are not stations;
5. stretches between stations' entry signals; block kind from the signals
   (Y/G → AB-4, boards → ALSO, no block signals → PAB or none);
6. functions in order of trust: lens colours → `.rtsdb` `UnitFlags`
   **values** (1 entry, 4 automatic, 5 entry under auto working; the first
   plan read them as bits) → sub-object descriptions → topology → `.rtsdb`
   routes → the name as a check; names generated by the CIS rules for
   nameless signals, marked;
7. joints and sections (signals, fouling points, stretch borders);
8. routes in two levels: elementary from each signal along its facing to
   every end of its kind (bounded by length and switches, a limit per
   signal), then variant and compound; flank switches by the Zusi rule;
   conflicts; every `.rtsdb` station route must be found (a check);
9. rule rows from the templates by function and lenses;
10. checks and doubts.

Golden numbers for the tests (research V): Kuban 56 entry, 76 block, 341
shunting signals, functions agreeing for 698 of 746; Uspensk 836 of 878.

### The diagram

`include/openrts/diagram/layout.hpp`:

```cpp
namespace openrts::diagram {
struct Slice;                        // a station or park cut at its entry signals
struct Edit { Key object; EditKind kind; int amount; };   // up/down, shift, hide, label, exit
struct Layout {                      // a grid: rows for tracks, columns along
    std::vector<TrackLine> tracks; std::vector<SwitchGlyph> switches;
    std::vector<SignalGlyph> signals; std::vector<Label> labels;
    std::vector<Stub> stubs;         // exits to stretches and collapsed parks
    int columns, rows; std::uint64_t hash;
};
Slice slice(const signalling::Infrastructure&, StationId, std::optional<ParkId>);
Layout build(const Slice&, std::span<const Edit>, Report&);
}
```

The builder (research G): kilometrage by topology; rows by the CIS rules
(a local test, a DAG and the longest path, the main tracks I/II drawn to the
middle); columns by difference constraints (shortest paths, SPFA); one pass
cutting crossings in the throats; ties broken by (s, id); never the global
coordinates for the order across (wrong on a curved station). No solver: the
constraints are differences, the longest path suffices. Edits are
constraints, not coordinates; an edit whose object is gone is reported. A
park's view is a cut of the station's layout with stubs to the collapsed
parks. The layout is computed on the client (deterministic; not sent).

`include/openrts/diagram/draw.hpp` (`openrts_diagram_ui`):

```cpp
struct LiveState;                    // sections, switches, signals, routes, trains by id
enum class Style : std::uint8_t { arm, relay };
struct Interaction { std::optional<Pick> hover, clicked, right_clicked; };
void draw(ImDrawList*, const Layout&, const LiveState&, Style, const DrawOptions&, Interaction&);
```

The colours of the `arm` style (a dispatcher among the testers,
2026-12-13): a train route set green, a shunting route yellow, a track or
section occupied red, free grey; a track's or section's occupancy is
shown within its signals (the same dispatcher): each signal stands at an
insulated joint, the end of a track circuit, so the diagram's sections end
at the signals. A joint is a short white stroke across the track, an
out-of-gauge one (негабаритный) red («Да, красный — негабаритный»). A real
МПЦ console's photo (the same dispatcher) shows the
same: a shunting route yellow, its occupied sections red. The screens'
images are drawn in these colours (redrawn 2026-12-13; a shunting route is
one yellow line, no longer a double white one). A train route runs green
through its switches and through a route signal inside the station
(маршрутный, as НМ1 on track IП on a МПЦ photo; `Function::route` in the
data), the route signal lit green like any; it is drawn as any train
signal on its track.

The switches (the same dispatcher, on screen 01): a switch's number stands
close to it, not across the track or away by the next one; every switch
has a normal (plus) and a reverse (minus) position, shown on the console
as a short stroke parallel to the track at the switch, on the branch the
switch is set to (plus on the straight or the switch's own normal branch,
as the signalling file gives it, minus on the other). The stroke is the
position's indication: while the switch moves there is none on either
branch (the dispatcher: «Переводится — нет черты в обоих направлениях»), as
when it has lost control; what tells them apart: while it moves the switch
flashes yellow, without control a small red circle stands on its point,
the number as usual («Только кружок», a real МПЦ console's photo; state
17). A
switch locked individually by the ДСП (the directive): an empty red square
on its point, the number as usual, no lock sign (a real МПЦ console's
photo, the same dispatcher). Apart from the stroke, a constant bar over or
under the number shows on which side the plus branch lies («так
обозначается плюсовое положение стрелок»: the bar on the plus side, the
stroke the present position, two marks; the same photos). A switch locked
by a route has no sign of its own: the route's band runs over it. A switch
with a movable frog (its own drive) is labelled «N/NС», as «11/11С» on the
photos (С: «оборудован переводным сердечником крестовины»); optional, only
where the signalling file marks it (`movable_frog`, set by the author: no
RTS data says so, the builder never guesses it). The
builder places a number
in the free cell nearest its switch on the side away from the track it
would cross; stage 1a's label count checks it is within one cell of its
switch.

The stretches (the same dispatcher): a ДСП's console shows no block
signals; each track of an adjacent stretch shows its approach and
departure sections only, two of them (the block sections nearest the
station, occupied red, free grey, with the stretch's direction), each
drawn as a chain of small arrows pointing the way trains run, not as a
plain line («Белые стрелки это участки приближения (серые свободны,
красные заняты)», a real МПЦ console's photo): one arrow per section
(«Три стрелки это участки приближения»), departure sections the same,
pointing away from the station, with no names on them («Не надо их
подписывать»); НП (ЧП) is the station's section from the entry signal to
the first joint («НП это участок от входного до первого изостыка»), drawn
as track, part of a route from that signal. The screens' images show them so, without block signals
(redrawn 2026-12-13); the author's views (editor, topology) keep the block
signals. The whole stretch, block by block, stays the
ДНЦ's view (stage 9's graph and the line).

Per track of each adjacent stretch (the same dispatcher, 2026-12-11 and
2026-12-13), next to the two sections, the console has its cells: the
stretch control lamp (any block section occupied: red, all free: grey),
two direction lamps (the arrow of the set direction lit, the other dark:
yellow when the station is set to receive on that track, green when it is
set to send; both flashing while the change waits for consent, as the
dispatcher confirmed), the «Смена направления»
button (the sending station's ДСП) and the «Дача согласия» button (the
receiving one's, lit while a change waits for it). The order is the same
on single- and double-track stretches and for turning back: change, then
consent, then the block signals of the opposing direction go dark and
those of the set one light (two-way automatic block); refused while the
track is occupied or a route is set onto it. The auxiliary change is for a
faulty automatic block only (the same dispatcher): while the model has no
block faults it is not built (`ChangeDirection::auxiliary` stays false);
the dispatcher describes it when faults are taken up.

## The tick on the server

`GameServer::tick` becomes phases (`net-protocol-v2.md`, "State
ownership"):

1. **Inputs**: network events, console text, the automation's requests →
   `World::submit` and the trains' inputs.
2. **Trains**: `step_own_trains` and the players' trains (their extents),
   writing nothing global; junction run-throughs and "wanted switches"
   become commands to the interlocking.
3. **Infrastructure**: `World::tick(dt × speed, extents, out)` with this
   tick's extents (its order above: occupancy, progress, commands, signals,
   derived, publish). Game time, not real time (today's signal step runs on
   real `dt`).
4. **Outputs**: replies, the change list to the clients (v2), the journal,
   the bell.

In RTS mode, the same phase runs the extracted interlocking around the RTS
`SignalSystem` (which stays the owner of its heads).

## Network

`include/openrts/net/v2/signalling.hpp`, protocol v2 message types 32–47:

| Type | Message | Direction | What |
|---|---|---|---|
| 32 | `sig_world` | s→c | mode, the infrastructure's hash, the signalling file's print, the rules' variant |
| 33 | `sig_snapshot` | s→c | the whole state of the districts the client is interested in |
| 34 | `sig_changes` | s→c | the tick's sorted change list, filtered by interest |
| 35 | `sig_command` | c→s | a `Command` (actor filled by the server from the login) |
| 36 | `sig_reply` | s→c | a `Reply` with reasons and the confirmation token |
| 37 | `sig_preview_ask` | c→s | a `SetRoute` to preview |
| 38 | `sig_preview` | s→c | candidates and what blocks them |
| 39 | `sig_journal` | s→c | journal entries (commands, responsible ones, refusals, alarms) |
| 40 | `sig_interest` | c→s | districts, stations or "near my train" |
| 41 | `driver_notice` | s→c | an order or notice to a driver (later) |
| 42 | `driver_ack` | c→s | "accepted" (later) |
| 43 | `sig_digest` | s→c | every 5 s: epoch, seq and a hash of the state per district of interest |
| 44 | `sig_resync` | c→s | "send me a snapshot": the epoch and the last seq the client applied |

**Numbering, gaps and resynchronisation.**
- Every published tick has `seq` (+1 per tick, 64-bit) within an `epoch`
  (a random 64-bit number given when the world is built: a server start, a
  reload of the signalling file, a new route). The infrastructure's hash
  goes with the epoch in `sig_world`.
- `sig_snapshot` carries (epoch, seq) and the whole state of the districts
  it covers (all of the client's interest, or the districts just added).
- `sig_changes` carries (epoch, `prev`, seq) and the changes of the ticks
  since `prev`, filtered by the client's interest. `prev` is the seq of the
  last message the server sent **to this client** (snapshot or changes),
  so ticks with nothing for him are skipped without a gap.
- The client applies a message only if its epoch is his and `prev` equals
  the seq he last applied. Otherwise (a gap, another epoch, a message he
  failed to decode) he stops applying, shows «нет данных» on the affected
  districts and sends `sig_resync`; the server answers with a snapshot at
  its current seq; the client drops any changes with seq ≤ the snapshot's.
  TCP keeps the order, so nothing has to be buffered.
- `sig_digest` every 5 s: the client hashes his copy of each district the
  same way (sorted by id, each object's fields and `rev`); a mismatch is a
  resync. A digest older than the client's seq is ignored.
- An interest change: the server sends a snapshot of the added districts
  (flagged partial, same epoch and current seq) and stops sending the
  dropped ones.
- A new epoch: the client derives the infrastructure again (or refuses if
  his files' hash differs) and takes a full snapshot.
- Commands carry the seq the sender saw (`seen_seq`), for the journal only:
  they are always checked on the server's current state.

The client derives the infrastructure itself from the same files (the
derivation is deterministic) and checks the hash at login; a different
hash: the console refuses with the reason and offers the server's file
(later). Interest: a ДСП his districts in full, a ДНЦ his area summarised
and a station opened in full, a driver the signals near him (the
`SignallingView` side).

## The user's side

Every screen, menu, dialog and state, drawn on the synthetic station
Берёзово and the line Сосновка — Берёзово — Липовая — Кедровая. Russian is
the interface's language; the pictures show it. Rules for all of them:
- a control's meaning is in its label or state text, never only in a
  tooltip; no text past a window's edge (wrapped or scrolled);
- everything that changes the interlocking is a command; its answer
  (done, waiting and why, refused and why) shows at the element and in the
  journal;
- responsible commands confirmed twice, with a reason and the counter;
- a legend is always on screen; shunting routes always look different from
  train routes;
- one selected train for every view (diagram, graph, queue, lists, 3D
  camera, the driver's window).

The windows live in the library `dispatch/` (`openrts_dispatch`; the
editors in the editor), as dockable ImGui windows, and two programs host
them: the АРМ program and the game client ("A program of its own"):

| File | Window |
|---|---|
| `dispatch_client.hpp/.cpp` | the console's mirror of the state (from v2 messages), the selected train, commands out, replies in |
| `station_window.cpp` | АРМ ДСП: the diagram, the command bar, park tabs, the object panel |
| `route_queue_window.cpp` | the queue as cards |
| `switches_window.cpp` | the station's switches |
| `responsible_dialog.cpp` | the two-step confirmation |
| `journal_window.cpp` | the journal with filters |
| `line_window.cpp` | АРМ ДНЦ: the line |
| `train_graph_window.cpp` | ГИД |
| `train_card_window.cpp` | a train's card |
| `automation_window.cpp` | AUTO/MANUAL, auto working, the automation's rules and preview |
| `why_window.cpp` | "why closed / why waiting / why occupied" trees |
| `inspector_window.cpp` | the interlocking inspector (admin, author) |
| `editor/src/signal_editor.cpp` | the signal editor |
| `editor/src/topology_editor.cpp` | sections, stations, parks, layout edits, routes, stretches |
| `editor/src/signalling_check.cpp` | the authoring diagnostics |

### A program of its own (decided 2026-12-13)

The АРМ is a program of its own, `openrts-arm.exe`: a dispatcher need not
start the game to work the consoles (the testers: the game is in the way,
its loading of the cars and the world took longer than the work). A
dispatcher who wants the 3D world too still logs in through the game client
as a dispatcher, as now (`--mp-console`): the same windows, the same server
login, nothing differs for the server.

- **What it is.** The UI only: no world, no terrain, no models, no trains
  simulated, no sound but the voice and the console's sounds. It starts in
  seconds and takes little memory, beside the game or on a second computer.
- **Drawn by OpenGL, no WebGPU** (the user, 2026-12-13): there is no heavy
  graphics in it, so it should start on a potato. OpenGL 3.3 core, down to
  3.0 (ImGui's own `imgui_impl_opengl3`, with GLFW); it never links the
  renderer or loads `wgpu_native.dll`. It runs on old integrated video, in
  a remote desktop and in a virtual machine; as the last resort Mesa's
  software `opengl32.dll` put beside it. For that ImGui's target is split:
  `openrts_imgui` (ImGui and its GLFW side, no renderer), `openrts_imgui_wgpu`
  (the game, the server's window, the editor), `openrts_imgui_gl` (the
  АРМ). `dispatch/`, `ui/` and `trackmap/` never include a renderer's
  backend: a picture they show (an icon) comes as an ImGui texture id from
  the program hosting them. A gain besides: ImGui's OpenGL side has the
  multi-viewport, so the АРМ's OS windows come with it.
- **One program for every role.** The ДСП, the ДНЦ (the line, ГИД, orders)
  and the admin's inspector are one program, not three: one login, one
  mirror of the state, one selected train for every view, and a ДНЦ often
  needs a station's window too (a station under central control is his). The
  server's role and districts decide what opens and what is allowed (a ДСП:
  his stations and the ГИД of the whole line with the ДНЦ's tools, the
  dispatcher among the testers 2026-12-13: «так же, как и для ДНЦ» (open
  choice 15); a
  ДНЦ: his line, its graph and its stations' windows, the commands where a
  station is his; an admin: the inspector too). Each role has its layout
  ("Раскладка ДСП", "Раскладка ДНЦ"), kept per server.
- **The game master's tab («Распорядитель»).** The technical part of
  today's Track control, what no real ДСП or ДНЦ does, goes to a tab of its
  own in the same program, apart from the railway work: placing a consist
  on the map, moving, lifting off and removing trains, their number, name
  and notes, owners (which player drives), traffic (AI) trains, chocks,
  paths; the game's time, pause and weather; placements saved and loaded;
  players (messages, kick, admit). The same commands as the server's
  window (`server.md`, "The window"), so nothing new on the server's side.
  - *Who sees it:* a right of its own from the server. By default the
    dispatcher's password gives both, the console and the game master, as
    today: a game's convention, accepted (the user, 2026-12-13); a server
    may split them (an event: the organiser places the
    trains, the ДСП only work the stations). The professional view hides
    the tab unless the person has the right.
  - *Without the route installed:* the server sends the list of consists
    (name, cars, length, kinds) and the paths; the place is picked on the
    map from the server's track lines. A consist's 3D preview only with the
    route's content installed.
  - *The game client keeps it* (the same library); only the 3D things stay
    the client's alone: the cameras, teleport, "jump to" in the world, and
    Track control in single player.
- **What it holds.** The windows of `dispatch/` and nothing else:
  - today's console in RTS mode (Track control with the station routes,
    junctions and signals; the console panel with its notices and the
    approach bell; players; chat, voice, the radio call), moved out of
    `viewer/src/` as they are;
  - from stage 4 the native windows (screens 01–37); the editors stay in
    the editor.
- **Login.** Protocol v2 as a console (`Role::console`) with the dispatcher's
  password, the server address and the nick, as `--mp-console`; the start
  form remembers them. A server speaking only RTS's protocol: refused with
  a Russian reason (the АРМ needs v2).
- **No route installed needed.** What the consoles draw comes from the
  server: the stations, sections, routes and their state, the diagram
  layouts (stage 4), and for Track control the track's lines (a v2 message
  sent once at login, compressed; the server has the network). A route
  found in the local install is used instead of the lines, the same
  content hash checked.
- **The game client keeps it.** `viewer` links `openrts_dispatch`; its
  console mode is the same code docked beside the 3D view; a player is never
  given the consoles (roles are the server's).
- **Shipped** in the same zip; the launcher gets an «АРМ ДСП / ДНЦ» button
  beside «Играть».

**In a browser (later).** The same АРМ built for the web (Emscripten,
WebGL 2 through the same `imgui_impl_opengl3`): a dispatcher on any
computer, a Mac, Linux or a tablet, nothing installed, the page served as
static files (openrts.dev, or the server's own). What it needs that the
desktop does not:
- **WebSocket:** a browser has no TCP or UDP; protocol v2's frames go as
  binary WebSocket messages, over TLS (`wss://`, the page being HTTPS):
  the server takes them on a port of its own, or the relay in front of it
  ends the TLS and passes them on (the VPS in front of the community's
  server);
- **voice** through the browser's audio and microphone (WebAudio,
  `getUserMedia`), after the text chat and the radio call's sound;
- **no OS windows:** another monitor is another browser window with its
  own view under the same login (the server lets one user hold several
  console sessions);
- touch for a tablet (ImGui's basic touch input).

Laid down now, while it costs little: the console's network session over a
transport interface (TCP now, WebSocket later); no Win32 calls in
`dispatch/` (files, clipboard, sound through `platform/` and `audio/`); the
UI never waits on a thread (the network on its own thread natively, the
browser's event loop on the web); settings through one store (a file
natively, the browser's local storage on the web). The web build itself is
stage 4b, after 4a stands and if dispatchers ask for it.

**Windows of the OS.** Any console window drags out of the main window into
a window of its own, a real Windows window: its own title («openRTS АРМ —
ГИД участка Сосновка — Кедровая»), its own taskbar entry, maximised or
borderless full screen on its monitor (a ДНЦ: the graph on one monitor, the
line on another, a station on a third; real АРМ ДНЦ work on two to four).
Dragged back, it docks again. Laid down in the architecture from the start,
because retrofitting it means finding every place that assumed one screen:
- **ImGui's multi-viewport** (the docking branch, `v1.91.9b-docking`,
  already built in): the GLFW side makes the OS windows; in the АРМ the
  OpenGL side draws them, ImGui's own. The game client's WebGPU side does
  not have it in that version: a console window dragged out of the game
  needs ours, each OS window in its own surface and swap chain
  (`ui/src/viewports_wgpu.cpp`), later and not needed for the АРМ.
- **Windows are instances, not singletons:** a window is a kind plus a key
  (station, district, line, time window), so two stations or two graphs
  are open at once, each in its own OS window if wanted.
- **Nothing assumes one screen:** sizes and positions from the window, not
  the display; the mouse in the window's own coordinates; a menu, dialog
  or toast opens over the window that raised it, on its monitor.
- **The layout** (which windows, docked or out, on which monitor, their
  keys) is kept per role and server; a window whose monitor is gone comes
  back into the main window.
- **Drawing only what changed:** an OS window redraws on a state change, a
  timer it shows or input, otherwise it waits; vsync per window must not
  make several windows wait on each other (presented only when drawn).
- **In the game client too:** the dispatcher with the 3D world drags the
  graph onto a second monitor; the game's exclusive full screen turns it
  off (borderless keeps it).

### Ergonomics (2026-12-13)

- **Interface scale and font size.** Two settings, «Масштаб интерфейса»
  (75–200 %) and «Размер шрифта», the default from each monitor's Windows
  scale (a 4K monitor beside a 1080p one: each window at its own). Apart
  from them, Ctrl + wheel zooms the diagram or the graph itself. For all of
  openRTS's interface, not only the consoles (today one 15 px font). How:
  ImGui 1.91 bakes its fonts at one size, so a change rebuilds the atlas
  and its texture, or openRTS moves to ImGui 1.92, whose fonts take any
  size per monitor (decided in stage 4a by a try of both). Rule for every
  window: sizes in font units, never fixed pixels; every screen checked at
  100 % and 150 % with no text past an edge (`ui/layout`'s wrap or scroll).
- **The graph, the diagram and the journal on other monitors:** "Windows of
  the OS" above; layouts ready for it: «Один монитор», «Два монитора: схема
  | ГИД и журнал», «Три монитора: участок | ГИД | станция».
- **Details hidden until asked.** A ДСП's screen by default: the diagram,
  the command bar, the queue, the journal. The "why" trees, the object
  panel's details, the history open by a «Почему?» button or a click and
  close again; every panel folds or closes (its place goes to the diagram);
  each detailed panel has «Подробности: показать / скрыть». Ids, revisions,
  ticks and the inspector only for the admin, the author or "for
  developers". A «Компактный» layout keeps only the diagram and the bar.
- **The game's mode and the professional mode: two separate things.**
  - *The rules* are the server's, the same for every dispatcher on it
    (fair play): «Игровые» (switch 1 s, the manual queue, a responsible
    command confirmed with a reason; the default) or «Профессиональные»
    (switch 3 s, paired 6 s; a route set as really, about 40 s; responsible
    commands in two steps with the counter and, by the setting, the ДНЦ's
    permission). Open choices 1, 3 and 4 are these presets.
  - *The view* is each person's own: «Игровой вид» (hints on the diagram:
    the possible ends lit, what to click next, a refusal with «Показать
    мешающее», bigger marks, the legend always shown) or «Профессиональный
    вид» (as a real АРМ: no hints, dense, the real symbols only, commands
    from the keyboard too: «Н 3П» typed and Enter, as a ДСП's command line).
- **Large stations with dozens of tracks.** The pictures show the small
  Берёзово; Краснодар-1 has dozens of tracks, so:
  - park and throat tabs (screen 10), the whole station when it fits;
  - labels by zoom: track numbers and signal letters always, section
    names and switch numbers from a size on, never shrunk below 13 px
    (hidden instead; shown for the selected object and in its panel);
  - the layout builder places the labels so they do not overlap and counts
    any that still do (stage 1a);
  - an overview strip with the frame of what is shown, dragged to move;
  - search (Ctrl+F): a signal, track, switch, section or train by its
    name, centred and flashing;
  - a picture of Краснодар-1's console drawn before stage 4 (screen 46),
    whole and by parks, to check the density.

![46](images/signalling/46-dsp-big-station.png)
![47](images/signalling/47-dsp-views.png)

### АРМ ДСП

![01](images/signalling/01-dsp-main.png)
1. **Main screen** (01): the station's diagram; the command bar (Поездной
   маршрут, Маневровый, Отмена, Пригласительный, Стрелки, Искусственное
   размыкание, Закрыть путь, Смена направления, Автодействие); tabs for the
   station, its parks and stretches; the object panel; the queue and the
   journal below; the status bar (link and ping, role and nick, who
   controls, game time). The block signals drawn on its stretches go:
   only the approach and departure sections are shown (above).

![02](images/signalling/02-dsp-route-start.png)
2. **Setting a route** (02): the start signal chosen; the possible ends lit;
   the path under the cursor previewed with its switches' positions and
   speed; the hint line names the keys. As on an МПЦ (the dispatcher among
   the testers): left click the start, left click the end (the route's end
   signal: Ч onto track I ends at НI), then confirm by the right button in a
   free place or on the end signal; only the confirmation sends the
   command, Esc drops the choice. The same in both views; in
   «Профессиональный вид» Enter confirms a typed route. The hint line
   becomes «ЛКМ — начало, ЛКМ — конец, ПКМ — подтвердить; Esc — отмена»
   (screens 01–02 show the older one). Every command goes the same way
   (the dispatcher: «Любое действие требует подтверждения ПКМ»): its
   directive on the command bar by the left button (a train route is the
   bar's default and needs none, a shunting route its «Маневровый»
   directive, as the dispatcher confirmed), its object(s) by the
   left button, the right button to confirm; Esc drops it. So the right
   button opens no menu on the diagram: an element's actions are on the
   object panel, where a left click picks the directive and the object at
   once, still confirmed by the right button. Responsible commands then
   ask their reason and second confirmation.

![03](images/signalling/03-dsp-route-variant.png)
3. **A variant route** (03): a "through" point; the variants listed with
   length and diverging switches.

![04](images/signalling/04-dsp-route-refused.png)
4. **Refused** (04): the reasons from the dictionary at the signal and in
   the journal; "queue it", "show what blocks"; the blocking objects
   outlined.

![05](images/signalling/05-dsp-signal-menu.png)
5. **A signal's menu** (05): route from it, shunting route, cancel,
   invitation (responsible), reopen, block, why closed, show in 3D,
   properties; unavailable items grey with the reason.

![06](images/signalling/06-dsp-section-menu.png)
6. **A section's menu** (06): artificial release (responsible), close the
   track, train number, why occupied, properties.

![07](images/signalling/07-dsp-responsible-confirm.png)
7. **A responsible command** (07): what will happen, the reason, the check
   box, the counter, two steps.

![08](images/signalling/08-dsp-cancel-timer.png)
8. **A cancel with the approach occupied** (08): the release bar and its
   countdown on the sections; the queue's card "cancelling".

![09](images/signalling/09-dsp-invitation.png)
9. **Invitation** (09): red and flashing moon-white while the ДСП holds
   ПКМ (how long, no timer, no extending), when the train's head reaches
   the signal (held till then), the journal's responsible entry; let go, it goes out at once,
   as on a lost connection.

![10](images/signalling/10-dsp-park-view.png)
10. **A park** (10): one park open, the others collapsed into stubs naming
    their controllers.

![11](images/signalling/11-dsp-handover.png)
11. **Two controllers, a handover** (11): the other district dimmed with its
    controller; handing a throat over; the shared switch's owner.

![12](images/signalling/12-dsp-offline.png)
12. **No link** (12): the last known state greyed in "no data", commands
    disabled, reconnecting.

### The route queue

![13](images/signalling/13-queue-panel.png)
13. **The queue** (13): cards in every state (setting, waiting and why,
    set, cancelling, refused, held), who asked (ДСП, ДНЦ, automation, plan),
    priority, hold, cancel; filters.

![14](images/signalling/14-queue-why.png)
14. **Why it waits** (14): the route's conditions as a tree with ✓/✗ and
    the estimate.

![15](images/signalling/15-queue-schedule.png)
15. **Routes from the plan** (15): the automation's cards with their times.

### Switches

![16](images/signalling/16-switch-menu.png)
16. **A switch's menu** (16): throw to + / −, block, auxiliary throw
    (responsible), local control, show in 3D, why it does not throw.

![17](images/signalling/17-switch-states.png)
17. **A switch's states** (17): plus, minus, moving (no position stroke on
    either branch), lost control, locked by a route, blocked, occupied,
    local control, run through.

![18](images/signalling/18-switch-table.png)
18. **The station's switches** (18): a table, a filter for the troubled,
    group commands.

![19](images/signalling/19-switch-aux.png)
19. **Auxiliary throw** (19): under an occupied section; responsible.

### АРМ ДНЦ

![20](images/signalling/20-dnc-line.png)
20. **The line** (20): stations as boxes with their control and AUTO/MANUAL,
    stretches with block sections and direction, trains with delays, alarms.

![21](images/signalling/21-dnc-station-open.png)
21. **A station opened** (21): the diagram under central control.

![22](images/signalling/22-dnc-direction.png)
22. **Changing a stretch's direction** (22): its conditions, the neighbour's
    consent, normal or auxiliary (the auxiliary one only with block faults,
    not built until then).

![23](images/signalling/23-dnc-control-request.png)
23. **A control request** (23): a ДСП asks for local control.

![24](images/signalling/24-dnc-order.png)
24. **An order to a driver** (24): template, text, sent, delivered, accepted.

### ГИД, the train graph

![25](images/signalling/25-gid-main.png)
25. **The graph** (25): plan thin, actual thick, forecast dashed, now; a
    station opened into its tracks; the selected train on every view. The
    plan colourless, the actual (and its forecast) coloured by the train:
    passenger and suburban red, freight by its kind (transit, сборный,
    вывозной, участковый), the dispatcher among the testers 2026-12-13;
    the freight kinds' colours asked of him (the mockups draw all freight
    blue meanwhile). The forecast dashed, in the train's colour (the
    dispatcher: «Прогноз пунктиром, а цвет в соответствии с типом
    поезда»).

![26](images/signalling/26-gid-edit-order.png)
26. **Changing the order** (26): one train's line dragged before another's;
    the effect shown before "apply".

![27](images/signalling/27-gid-edit-track.png)
27. **Changing the receiving track** (27): a stop dragged to another track.

![28](images/signalling/28-gid-conflict.png)
28. **A forecast conflict** (28): the alarm on the lines, two proposals,
    accept or reject.

![29](images/signalling/29-gid-train-card.png)
29. **A train's card** (29): plan and actual by station, consist, driver,
    route, actions, each actual mark's source («автомат» / «вручную»). A
    single click on a train's line opens it and selects the train (the
    dispatcher among the testers: «Клик должен быть одинарным»); a drag
    edits (26, 27). Its fields follow a real ГИД's train card the
    dispatcher sent (2026-12-13), the fields and not the look: the last
    operation with its one-letter code beside the name (П arrival, О
    departure, С passing, as there; the dispatcher), its time, track and
    park, and its source (СЦБ, that is
    automatic, or by hand) with the stations it was read between; the norm
    graph's time and the deviation (+0:02); the mass, the length in
    conventional wagons with and without the locomotive, the axles (52 × 4)
    and tonnes per axle; the head and tail wagons' numbers; the wagons by
    kind and the special ones (out of gauge, dangerous goods, livestock);
    the locomotive's series and number; the crew's report time and hours
    at work (for a player, since taking the train); the line track the
    train leaves by; the train index (formation station, number,
    destination) where the stations have ЕСР codes.

### Automatic routes

![30](images/signalling/30-auto-station.png)
30. **A station's automation** (30): AUTO/MANUAL by direction, auto working
    routes, the plan's route setting, how early.

![31](images/signalling/31-auto-rules.png)
31. **The rules** (31): condition → route, priority, "only if free".

![32](images/signalling/32-auto-rule-dialog.png)
32. **A rule** (32): its dialog and its overlap check.

![33](images/signalling/33-auto-preview.png)
33. **What the automation will do** (33): the next 15 minutes' actions,
    skip, do now, take a train off the automation.

### Diagnostics

![34](images/signalling/34-diag-author.png)
34. **The author's check** (34): errors, warnings, notes; go to, fix
    automatically, hide.

![35](images/signalling/35-diag-why-closed.png)
35. **Why a signal is closed** (35): the conditions' tree.

![36](images/signalling/36-diag-inspector.png)
36. **The interlocking inspector** (36): resources, routes, the last
    commands with their phase and result.

![37](images/signalling/37-diag-log.png)
37. **The journal** (37): filters by station, kind, actor; responsible
    entries with reason and counter.

### The signal editor

![38](images/signalling/38-sig-editor.png)
38. **A signal** (38): name, station, functions, lenses, indicators, ALS;
    the live preview with a situation (route, free blocks, the next signal,
    invitation) and the resulting indication.

![39](images/signalling/39-sig-table.png)
39. **The aspect table** (39): rows in order, the template, an unreachable
    row marked, back to the template.

![40](images/signalling/40-sig-lenses.png)
40. **Lenses of an RTS model** (40): the model's lens marks ↔ letters and
    colours.

### The topology editor

![41](images/signalling/41-topo-sections.png)
41. **Sections and joints** (41): over the diagram, add or remove a joint.

![42](images/signalling/42-topo-station.png)
42. **A station and its parks** (42): name, ESR code, border, tracks with
    useful lengths, parks.

![43](images/signalling/43-topo-layout.png)
43. **Correcting the layout** (43): handles, the edits' list, rebuild keeping
    them, lost edits.

![44](images/signalling/44-topo-routes.png)
44. **The route table** (44): generated routes, switches, flank, speed, auto
    working, found in `.rtsdb`, conflicts of the selected one.

![45](images/signalling/45-topo-stretch.png)
45. **A stretch** (45): tracks, block kind, two-way, block sections, ALS.

![00](images/signalling/00-kit-sample.png)
The legend of every element and state: 00.

## Stages

Each stage: what it builds, where, and when it is done. Nothing is done
until its "Done when" holds. The order follows `native-signalling.md`; 1a is
new (independent of the server), 9 gathers the automation and the graph
after multiplayer. The testers' advice stands: nothing that changes play
comes before the multiplayer is stable; stage 1 goes with protocol v2 step 3
(both are the state's ownership), 1a, 2 and 3 can go before it (they change
no play). 2a, the ALS codes by section over the RTS database (a dispatcher
among the testers), changes the КЛУБ's codes and goes after stage 2. 4a, the АРМ as a program of its own, needs none of the native work
and can go first of all; 4b, the same АРМ in a browser, after it if asked for.

### Stage 1: the interlocking out of `game_server.cpp`

**Builds.** `signalling/` with `infrastructure`, `state`, `commands`,
`reasons`, `occupancy`, `interlocking`, `world` (RTS mode only: no native
signals, no rules). The sections at signals and fouling points (with lock
direction), diamonds as one section of both tracks, the switches with a
throw time, the route state machine (steps 1–8), approach locking as today
(the 2026-12-06/12-10 rules) and the new rules behind flags (preliminary and
full locking, the interrupted cancel, the shunting signal closed by the tail,
two-stage sectional release), the queue with reasons, `Command` with
`Actor` and the responsible form, the change list, input checks and a work
limit per tick.

**Moves.** From `game_server.cpp`: `HeldRoute`, `routes`, `locked`,
`leg_blocked`, `fit_to_occupancy`, `release_route`, `releasing`,
`waiting_routes`, `step_segments`' locking part, `open_signals` /
`close_signals` (kept as the RTS adapter: permission → a manual unit open),
the free-route id offset (gone: routes have their own ids). The RTS hand
route 0x4619, `.rtsdb` segments, the console's `route`/`junction` commands
and the map's requests all become `Command`s. `TrackTraveller::leave` and
`Train::step` stop writing `JunctionState::occupied`/`clearance`: the
occupancy comes from `OccupancyBuilder`; run-throughs and wanted switches
become commands. The signal step runs on game time.

**Files.** New: `include/openrts/core/ids.hpp` (the ids moved from
`net/v2/ids.hpp`, which keeps aliases; target `openrts_ids`),
`include/openrts/signalling/api/{view,extent,values}.hpp` (target
`openrts_signalling_api`), `include/openrts/signalling/{infrastructure,state,
commands,reasons,occupancy,interlocking,world,change_log,confirmations}.hpp`,
`signalling/src/*.cpp`, `signalling/CMakeLists.txt`, `tests/interlocking_test.cpp`,
`tests/deps_check.cmake` (`openrts.deps`).
Changed: `server/src/game_server.cpp` (−3 000 lines or so),
`include/openrts/server/game_server.hpp`, `server/src/console.cpp`,
`simulation/src/track_traveller.cpp`, `simulation/src/train.cpp` (junction
writes only), `simulation/src/track_network.cpp`,
`include/openrts/simulation/track_network.hpp`, `simulation/src/signals.cpp`
(occupancy from the builder), `ui/src/text_server.cpp` (reasons).

**Done when:**
- `server_test`, `content.server_kuban`, `signal_test`, `path_test`,
  `track_test` pass unchanged, with the same numbers (RTS mode keeps its
  behaviour; the new rules' flags off in RTS mode);
- `interlocking_test` on synthetic graphs (the `throat_track` fixture and
  three new ones: a through station, a junction station with a diamond, a
  two-way stretch): a refused set changes nothing; each conflict kind;
  flank protection; preliminary vs full locking; the cancel times and the
  interrupted cancel; sectional release order with a flickering section;
  the queue's order and reasons; every reason code's text exists in Russian;
- no write to `JunctionState` from the trains' step (a test steps two trains
  in both orders and gets the same state, bit for bit: "State ownership" 4
  and 6);
- the signal step on game time: at ×4 speed approach locking takes 45 s of
  real time for 180 s of game time;
- a live run on Kuban: routes set and cancelled from a console and by the
  `.rtsdb` segments as before;
- instances: setting a route twice gives two instance ids; a cancel of an
  ended instance is refused with the series' live instance named and does
  not touch it; auto working's next lock is a new instance of the series;
  no instance id is reused across a save and load;
- the tick's order: a route asked in the same tick as a train enters its
  first section is checked against that occupancy (refused or waiting, never
  locked onto the train);
- unknown occupancy: a player's train silent past the extrapolation makes
  its sections unknown; no route locks through them, their signals stop,
  sectional release waits, and all of it recovers on a fresh position;
- confirmation tokens: refused for another user, another session, other
  arguments, an expired or used token, another infrastructure hash; a
  changed revision of a touched object gives a new confirmation instead of
  executing; the counter grows only on execution;
- `openrts.deps` passes: no cycle; `openrts_simulation`,
  `openrts_trainplugin`, `openrts_net` do not link `openrts_signalling`;
- every interface that names a train takes `TrainId` (64-bit).

### Stage 1a: the station diagram builder

**Builds.** `diagram/` layout (`slice`, `build`, edits as constraints),
the stations, tracks and parks from labels and `.rtsdb` (derivation step 4,
in `signalling/derive_stations.cpp`), `openrts-signalling --layout <station>
--png` for checking.

**Files.** New: `include/openrts/diagram/layout.hpp`,
`diagram/src/{slice,rows,columns,crossings,edits}.cpp`,
`diagram/CMakeLists.txt`, `tools/signalling-check/`, `tests/diagram_test.cpp`.

**Done when:**
- synthetic stations (through, junction, terminal, with a hump) laid out
  with no crossing that the topology does not force, I/II in the middle;
- Краснодар-1 on Kuban laid out with no hand edits: every switch and track
  placed, both real crossings kept, at most 8 extra crossings (the
  prototype's) — then fewer as the crossing pass improves; within
  151 × 33 cells; under 200 ms;
- an edit (track up, switch along) survives a rebuild; an edit on a removed
  object is reported;
- the park's cut has stubs to its neighbours;
- every station of Kuban and Uspensk lays out without an error (counted);
- labels: on Краснодар-1 whole at 1920 × 1080 and on each of its parks, no
  two labels overlap (the builder's count), track numbers and signal
  letters at 13 px or more at 100 % scale.

### Stage 2: one read interface

**Builds.** `SignallingView` with its four channels; `rts_view` over
`SignalSystem`; every reader moved onto it.

**Files.** New: `include/openrts/signalling/view.hpp`,
`signalling/src/rts_view.cpp`. Changed: `simulation/src/klub.cpp`,
`trainplugin/src/dll_world.cpp`, `simulation/src/electronic_map.cpp`,
`simulation/src/traffic.cpp`, `viewer/src/signal_view.cpp`,
`trackmap/src/track_map.cpp`, the 0x460C sender in `game_server.cpp`.

**Done when:** render checks of signals on Kuban unchanged (zero differing
pixels, TAA/DLSS off); `klub_test`, `electronic_map_test`, traffic tests,
`server_test` unchanged; no reader includes `signals.hpp` except `rts_view`
and the RTS host.

### Stage 2a: ALS codes by section over the RTS database

A dispatcher among the testers (2026-12-13): no model of the circuit (feed
and relay ends, shunt, faults), but the ALS coding by insulated sections,
as a layer over the RTS database as it is, the sections' ends at first the
signals (their markers on the TDB).

**Builds.** In RTS mode `rts_view`'s `cab()` gives the code of the section
the train's head is on, not one made of the next signal's aspect seen
ahead: the sections run from signal to signal (each signal an insulated
joint, the end of a track circuit), each coded by the signal at its far
end (red: КЖ, yellow: Ж, green: З; the rows as data, the dispatcher's
earlier notes on the codes in them); station tracks coded along a set
train route only, side tracks and shunting routes none. The code changes
where the head crosses a joint, not at a distance before a signal.

What the content already says about uncoded sections (testers,
2026-12-13): most diverging routes are not coded; routes mark them with
`T_Always_W` heads (a script that always gives RESTRICTING) on the
crossovers and turnouts, both ways, so that in RTS a train going straight
gets green, to the side two yellow, and past the signal white on the cab;
whole tracks are uncoded on Uspensk and Chernyshevsk. Stage 2a keeps
these markers working: a section ending at a `T_Always_W` head carries no
code (white). A cab's yellow may stand for yellow or flashing yellow, or
for green and yellow with four-aspect blocks, and КЛУБ-У's commands К280
and К282 (the driver tells it the next signal is not red after a yellow
or a white) exist because the codes do not reach through a signal: the
КЛУБ's side, the train logic's (the user's craft), not the coding's.

**Files.** New: `signalling/src/cab_coding.cpp`, `tests/cab_coding_test.cpp`.
Changed: `signalling/src/rts_view.cpp`; `simulation/src/klub.cpp` reads it
through `cab()` (stage 2). The locomotive DLLs keep their aspects ahead
(they make their ALSN themselves).

**Done when:** a scripted run on Kuban and Uspensk changes the КЛУБ's code
at the joints and only there; a section before a red gives КЖ from its
joint on; a side track gives none; the КЛУБ's code delays (`klub_test`)
hold; the RTS signals' render and `server_test` unchanged.

### Stage 3: the native model, headless

**Builds.** The derivation (steps 1–10), `signalling.json5` and the derived
file with keys and `was`, the rules (`cis_rules`, templates as embedded
data), the engine (reverse index, rounds, timers), the RTS aspect derived,
`native_view`. A preview only: the viewer draws native lenses on one
station of an RTS route as an overlay, nothing in play.

**Files.** New: `include/openrts/signalling/{derive,rules,engine,view,
signalling_file,keys}.hpp`, `signalling/src/derive_*.cpp`,
`signalling/src/cis_rules.cpp`, `signalling/data/cis/*.json5`,
`cmake/embed_data.cmake`, `tests/signalling_derive_test.cpp`,
`tests/cis_rules_test.cpp`, `tests/signal_engine_test.cpp`.

**Done when:**
- Kuban: 56 entry, 76 block, 341 shunting; functions agree for ≥ 698 of 746;
  Uspensk ≥ 836 of 878; every `.rtsdb` station route found among the
  generated ones (or listed with the reason);
- the derived file is byte-identical across runs and machines;
  `signalling.json5` edits survive a rebuild; a changed source under an
  edit gives a conflict, not an overwrite;
- CIS rules: AB-3 and AB-4 sequences behind a train; a diverging route two
  yellow, the upper flashing when the next is open; invitation; shunting
  moon-white and blue; an exit's two greens or indicator by mast; ALS codes
  by section; the RTS aspect agreeing with the meaning;
- the engine: dirty recompute = full recompute on random changes; 1 thread
  and 8 threads give byte-identical states; an oscillating pair shows
  `stop` with `unsettled`, is reported once a minute and settles when its
  input changes; a table reaching no row shows `stop` with `rule_failed`;
  no signal ever permits after a failed or unfinished evaluation;
- `Indication` carries CIS route indicators in `displays` and ALSN in `cab`;
  `data` and `extra` stay empty;
- the preview draws native lenses on Титаровка (default first station) with
  a slider of free blocks.

### Stage 4: the diagram on the consoles

**Builds.** `diagram_ui` drawing (styles АРМ and relay), the console windows
of the ДСП (screens 01–19, 34–37 without editing), `dispatch_client`,
protocol v2 messages 32–40, districts as the model (a station = a district
by default), parks, the journal, the selected train. In RTS mode too (the
stations and sections of stages 1 and 1a).

**Files.** New: `include/openrts/diagram/draw.hpp`, `diagram/src/draw_*.cpp`,
`include/openrts/net/v2/signalling.hpp`, `net/src/v2/signalling.cpp`,
`dispatch/src/*`, `server/src/signalling_host.cpp`. Changed:
`viewer/src/track_control.*` (its route menus call the same commands),
`viewer/src/console_panel.*`, `viewer/src/net_session.*`,
`server/src/game_server.cpp`, `server/src/server_window.cpp` (the diagram
tab), `ui/src/text*.cpp`.

**Done when:**
- every screen 01–19 and 34–37 exists as drawn (or its difference is
  written in this document);
- a route set by clicks on the diagram, its preview and its refusal reasons
  equal the server's (a scripted test through the v2 messages);
- headless bots (`openrts-bots`) on two consoles set and cancel routes on
  one station at once: the replicated state equals the server's after each
  tick; the change list goes within one tick;
- Краснодар-1 opened by parks on Kuban, live; its whole station and each
  park readable at 100 % and 150 % (labels as stage 1a, search finds every
  signal, track and train), as screen 46;
- the game's and the professional view on the same station: the hints
  only in the first, the keyboard command line in the second; the server's
  rules preset the same for both;
- the old map menus still work (they send the same commands);
- replication: a test drops, reorders and corrupts `sig_changes` between
  the server and a bot console; the client notices every gap by `prev`,
  shows «нет данных», resyncs and ends equal to the server; a digest
  mismatch (a change applied twice on purpose) resyncs; a server restart
  (new epoch) makes the client take a full snapshot.

### Stage 4a: the АРМ as a program of its own

Needs no native signalling: it starts with today's console in RTS mode and
can go before stage 1, right after protocol v2 step 1 (built). The native
windows of stage 4 join it as they come.

**Builds.** The library `dispatch/` with today's console moved into it
unchanged (Track control, the console panel, players, chat, voice, the
radio call, the bell, the console's network session; the game master's
tab split from the railway work); `openrts-arm` hosting
it in a window of its own with its start form, drawn by OpenGL (ImGui's
target split, no WebGPU in it); the windows as instances and draggable out
into OS windows (multi-viewport, ImGui's OpenGL side), the layouts per role
and server; the game client hosting the same library; the
track's lines from the server for an АРМ without the route; the launcher's
button.

**Files.** New: `dispatch/CMakeLists.txt`, `include/openrts/dispatch/*.hpp`,
`dispatch/src/*` (moved from `viewer/src/track_control.*`,
`console_panel.*`, `players_panel.*`, `chat_window.*`, `console_bell.*`,
`radio_call.*`, the console part of `net_session.*`), `arm/CMakeLists.txt`,
`arm/src/main.cpp`, `arm/src/arm_window.cpp` (the window, the start form,
the docking, the layouts), `include/openrts/dispatch/transport.hpp` (TCP
now, WebSocket for 4b), `include/openrts/net/v2/track_lines.hpp`,
`net/src/v2/track_lines.cpp`. Changed: `viewer/CMakeLists.txt`,
`viewer/src/viewer_scene.cpp`, `viewer/src/window_viewer.cpp` (host the
library), `server/src/game_server.cpp` (the lines at a console's login),
`CMakeLists.txt` (ImGui's targets split: core, `_wgpu`, `_gl`),
`game/src/launcher.cpp`, `ui/src/text*.cpp`, `docs/server.md`.

**Done when:**
- `openrts-arm` logs in to a Kuban server as a ДСП and does everything the
  console does in the game client today (routes, junctions, signals,
  notices, the bell, chat, voice, the radio call), with no route installed;
- it is ready within 5 s of the login and uses a small fraction of the
  game's memory (measured on Kuban and written here);
- no WebGPU in it: `openrts-arm.exe` does not link `openrts_renderer` nor
  depend on `wgpu_native.dll` (the `openrts.deps` test checks the link,
  `dumpbin /dependents` the file); it runs on OpenGL 3.0 and on Mesa's
  software `opengl32.dll` at a usable speed (measured);
- the game client's console mode works as before, the same windows;
- a console window dragged out becomes an OS window with its own title and
  taskbar entry, works on a second monitor (clicks, menus, dialogs open
  there), docks back; two Track control windows of two stations at once;
  the layout comes back after a restart, and with a monitor unplugged its
  windows come back into the main one;
- an idle АРМ with three OS windows draws only on changes (measured: CPU
  and GPU near idle);
- the game master's tab in the АРМ without the route: a consist placed on
  the map, moved, its owner set, a traffic train started, time and pause;
  with the right split off, a ДСП's АРМ has no tab and the server refuses
  such commands from it with the reason;
- interface scale and font size: every console window at 100 %, 150 % and
  200 % with no text past an edge; a window moved to a monitor of another
  Windows scale takes it; the details panels fold and the «Компактный»
  layout leaves the diagram alone;
- bots: an АРМ and a game-client console on one station at once see the
  same state;
- a server without protocol v2: refused with the reason.

### Stage 4b: the АРМ in a browser (later, if asked for)

**Builds.** The АРМ built with Emscripten (WebGL 2), served as static files;
protocol v2 over WebSocket (binary messages, `wss://`), taken by the server
or ended at the relay; the browser's audio for the bell and the radio call,
then voice; several browser windows as several console sessions of one
login; touch.

**Files.** New: `arm/web/` (the page, the Emscripten settings),
`dispatch/src/transport_websocket.cpp`, `server/src/websocket.cpp` (the
handshake and framing on the server's side), `docs/arm-web.md`. Changed:
`arm/CMakeLists.txt`, `audio/` (a web output), `server/src/tcp_server.cpp`.

**Done when:**
- the page on openrts.dev logs in to the community's server through the
  relay as a ДСП and works a station as the desktop АРМ does, in Chrome,
  Firefox and Safari (a Mac and a tablet among them);
- two browser windows of one login, a station and the graph, stay in step;
- the server's WebSocket refuses a frame not protocol v2's, as its TCP
  does.

### Stage 5: native signals in play

**Builds.** A route in native mode (the whole route: `signalling.json5`
with `mode: openrts`), signals opened only by the interlocking, AB-3, AB-4,
ALSO, stretches with directions, ALS codes by section, invitation (route and
command), auto working, artificial release, blocks and service commands,
the full route life without flags. Single player first (the same server
core).

**Files.** Changed: `signalling/src/*` (behaviour), `viewer/src/signal_view.cpp`
(lights from `native_view`), `trainplugin/src/dll_world.cpp` (RTS aspects
from the indication), `simulation/src/klub.cpp` (`CabReading`),
`server/src/server_route.cpp` (mode by the file).

**Done when:**
- on the first station's route in native mode: a train runs its path under
  native signals in single player with the КЛУБ reading the codes, the DLL
  locomotives seeing RTS aspects, and no SPAD a correct driver would make;
- every CIS rule test of stage 3 holds in play (a scripted run with
  `openrts-signalling --run`);
- the same route in RTS mode is unchanged (switching the file off).

### Stage 6: multiplayer

**Builds.** Districts as powers (a command outside the actor's district
refused with the controller's name), roles per command, handover (people,
the ДНЦ, the automation; requests of the automation dropped on a take-over;
the automation adopting a leaving person's routes), the station modes
(central, reserve, autonomous; local throats), the neighbour's consent for a
direction change, the journal and counters visible to the ДНЦ and admins,
interest per district, the hash at login. Needs protocol v2 steps 1–3.

**Files.** Changed: `server/src/signalling_host.cpp`, `server/src/game_server.cpp`
(logins → actors), `net/v2/signalling.*`, `dispatch/src/*`
(screens 11, 20–24), `docs/server.md`.

**Done when:**
- bots as two ДСП and a ДНЦ on Kuban: commands outside a district refused
  with the reason; a handover mid-route keeps the route; the automation
  adopts a disconnected ДСП's district by the setting;
- the replicated state of 64 bots by interest equals the server's; the
  bandwidth per console under a set limit (measured);
- a v0.71-style client is refused at the hash with a Russian reason.

### Stage 7: authoring

**Builds.** In Track control and then in the editor: the signal editor
(38–40), the topology editor (41–45), the author's check (34), edits with
`was`, the doubts list, the personal layout. The editor's `Signal`
component gets the native kind (`editor.md` stage 5).

**Files.** New: `editor/src/signal_editor.cpp`, `editor/src/topology_editor.cpp`,
`editor/src/signalling_check.cpp`. Changed: `viewer/src/track_control.*`,
`include/openrts/signalling/signalling_file.hpp`.

**Done when:** every screen 34, 38–45 exists as drawn; an author makes a
station on Kuban native from scratch (functions, a joint, a route's flank
switch, a layout edit) and the file round-trips; every diagnostic of the
list has a synthetic case.

### Stage 8: Luau rules

**Builds.** A `Rules` in Luau: the same `Situation`, read only, a pure
function with a budget, one VM per worker thread, a fixed API version;
route checks as "veto + reason" only. Written into `scripting.md`.

**Done when:** the CIS tables re-expressed in Luau give the same
indications over the stage 3 tests; a rule over budget or throwing an error
is stopped, its signal shows `stop` with `rule_failed`, the journal says
why, three failures in a minute switch that rule off until a reload; 1 and
8 threads agree.

### Stage 9: plans, forecast, automation, the graph (after stage 6)

**Builds**, in the order research E gives:
(a) train plans on the server (stops, tracks, times, order, holds; edits as
a difference with a journal; from the timetables the server runs) and the
graph read-only (25, 29) with the executed graph written by itself and
exported; (b) automatic route setting as a module (client of the API): AUTO
/ MANUAL per district and direction, in MANUAL a suggestion to the ДСП,
never cancelling a route, a manual route outside the plan taking the train
off the automation (15, 30–33); (c) graph edits by mouse (26, 27); (d)
forecast alarms with proposals (28); (e) notices to drivers with "accepted"
(24, messages 41–42); (f) the forecast by block sections. The graph opens to
a ДСП as to the ДНЦ, the whole line (open choice 15). The executed graph
marks itself; a mark by hand, by any ДСП or ДНЦ, only as an exception where
the automatic one did not come; each mark keeps its source, «автомат» or
«вручную» (who and when), shown in the train card (29) and the journal.

**Files.** New: `signalling/src/automation/*.cpp`, `server/src/train_plans.cpp`,
`dispatch/src/train_graph_window.cpp`, `automation_window.cpp`.

**Done when:** a scripted game where the automation runs a station by the
plan for an hour with no human, no route refused that it asked for twice,
and every line on the graph matching the trains' actual runs; graph edits
change the automation's next actions as previewed.

## Tests and tools, summarised

| Test / tool | Stage | What |
|---|---|---|
| `interlocking_test` | 1 | the route life, conflicts, release, cancel, queue, reasons |
| `server_test`, `content.server_kuban` | 1, 2 | RTS mode unchanged |
| `diagram_test` | 1a | layouts of synthetic stations and Краснодар-1 |
| `signalling_derive_test` | 3 | golden numbers, `.rtsdb` routes found, determinism |
| `cis_rules_test` | 3, 5 | the CIS sequences |
| `signal_engine_test` | 3 | dirty = full; threads agree |
| `signalling_net_test` | 4, 6 | bots on consoles; replication equals the server |
| `server_test` (АРМ login, track lines) | 4a | a console without the route; the lines equal the server's network |
| `openrts-signalling` | 1a–5 | `--derive --report`, `--layout --png`, `--run <script>` |
| render checks | 2, 5 | RTS signals unchanged; native lenses drawn |

## Open choices (defaults used above)

1. A switch's throw time: **1 s (default)** as the user said; the research's
   real times 2.5–3 s, paired 5–6 s, as a "realistic" preset.
2. The approach: by the CIS rules in native mode **(default)**; "one
   section" stays RTS mode's setting.
3. Responsible commands: confirmation, reason, counter, journal
   **(default)**; the ДНЦ's permission as a setting.
4. The ДСП's manual queue: kept **(default)**; "realistic set, 40 s" as a
   setting.
5. Districts and shared throats: districts are powers; the author gives a
   throat to one district; a route through another district with its
   controller's consent **(default)**.
6. A station without a person: the ДНЦ if present, else the server's
   automation by the plan; handovers explicit **(default)**.
7. The console's style first: АРМ **(default)**, the relay panel second.
8. The ИСИ reference: the Russian text as the base, Ukrainian differences as
   a variant **(default)**.
9. The first station: Титаровка for native signals (then Каневская),
   Краснодар-1 for the diagram **(default)**.
10. Native mode over an RTS route: the whole route at once; stage 3's
    one-station overlay is a preview only **(default)**.
11. Invitation: **settled** by the dispatcher among the testers
    (2026-12-13): as in МПЦ, the route prepared (switches locked), the
    directive given and confirmed with ПКМ (the right mouse button) held
    until the train's head has passed the signal, which then closes behind
    the head as any signal; let go earlier, it goes out; no timer, no
    extending, no simplified mode (holding till the head passes is short).
    ИСИ's red and flashing moon-white. A responsible command with a reason,
    in the journal, the counter of responsible commands a must (the
    dispatcher: «Да, ответственная. Счётчик обязательно»).
12. The ДНЦ's console: CIS first with a graph that writes itself; plans and
    automatic route setting later as the automation's layer **(default)**.
13. The modes: the server's rules «Игровые» and the view chosen by each
    person, «Игровой вид» for a new dispatcher **(default)**.
14. A ДСП's stretch tabs: the station's diagram shows two approach and
    departure sections per stretch track; a tab with the whole stretch,
    block by block, is extra, as some МПЦ consoles have it (the dispatcher
    among the testers leaves it to the developer): kept as a tab, off the
    main diagram **(default)**; the user decides.
15. A ДСП's ГИД, **settled** by the dispatcher among the testers
    (2026-12-13): the same tools as the ДНЦ's («так же, как и для ДНЦ»);
    the whole line; the graph marks itself, and anyone, ДСП or ДНЦ, marks
    by hand only in exceptional cases («если не нарисовалось
    автоматически»); the train card shows each mark's source, «автомат» /
    «вручную». Two hand edits of one mark: the last stands, both in the
    journal **(default)**.
