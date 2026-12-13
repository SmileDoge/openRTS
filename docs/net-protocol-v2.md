# openRTS network protocol v2: a draft under discussion

Status: the plan (2026-12-13). Decided so far: leaving RTS's model, the
server computing the trains and their cabs' brains, the scale (below). The
plan of `net-authority.md` §9 (steps 0–5) stands until this one replaces
it. Step 1 is being built (2026-12-13): the message format, the opening and
the fallback, legacy envelopes, pings, never-reused train numbers, lasting
car numbers, structure versions and their digest, one writer per train
(`net.md`, "Protocol v2"). Bots over the real protocol and a slow
link (`openrts-bots`), placements keeping car numbers: built. Moved to
step 3 (the user, 2026-12-13, so that `step_world`, the DLLs and the
couplings are not reworked twice): the state's owners and the commands
between them ("State ownership" below), stamping per-car packages with the
structure's version (while clients change structures themselves the stamp
could not be exact) and cargo's writer (still open to all).

The idea: leave RTS's network model instead of patching on top of it, and
go from the top down: what the server needs, who writes each piece of
state, and how clients ask. The network game is openRTS to openRTS only
(2026-11-24), so the protocol can be openRTS's own. The locomotives' DLLs
stay: they are content, not the network model.

What "RTS's model" means here, to be dropped: train kinds as the source of
rules (PLAYER, STATIC, LOOSE), positions every 1.5 s (0x4603), cars
addressed by their index in the train, looks and sounds as one-off events,
the nick as the player's identity, couplings and cuts applied by clients and
replayed by every peer.

## Decided by the user

1. Leave RTS's model; build from the top down.
2. The server gets each train's position, acceleration and the like, and the
   **state** (not events) of its lights and sounds.
3. A coupling is asked of the server; clients do not couple on their own.
4. Where two players' trains meet, the server decides.
5. **The server computes every train** (2026-12-13): its body (dynamics,
   couplers, air, contacts, couplings and cuts) and its brain (the cab, its
   controls, electrics, the DLLs). The driver's client sends its hands; see
   "Who computes physics".
6. **The scale** (2026-12-13): aimed at 64 players and 15 000 cars, built to
   grow to 256+ players and 30 000+ cars without rewriting the core or the
   protocol; a session of 2–8 players costs little and runs on one
   participant's PC. One server core for both the listen server and the
   dedicated one. The threaded tick, physics islands, sleeping trains and
   interest management from the start; the number of active trains, the
   replication rates, the worker threads and the connection limits are
   settings, their practical limits measured by benchmarks, never fixed by
   the protocol.
7. **Refinements** (2026-12-13, accepted by the user):
   - lasting identities are 64-bit at once: for worlds that live long, for
     saves, and so that no number is ever reused; arrays inside keep 32-bit
     indices;
   - threads are designed from step 1, though turned on in step 4: each
     piece of state has one clear owner, no global mutable state, the
     dependencies between subsystems explicit;
   - the test bots speak the real protocol: they connect, send commands,
     take snapshots, live through lost packets and reconnects; no calling
     the server's functions directly;
   - the message format and the protocol version's negotiation come in
     step 1, so the first steps are not built on the legacy they replace.

## Proposed additions (to discuss)

1. **Lasting identities.** Every car has a 64-bit number for good (kept in
   the save) that does not change at couplings, cuts or handovers. A
   train's number is never reused. Every per-car package is addressed by
   the car's number, not its index in the train; on the wire the numbers go
   as varints, so a small number costs as little as a 32-bit one.
2. **One writer per field.**
   - The server: a train's structure (its cars and a version), its motion
     and visible state (lights, sounds, doors, pantographs), its owner,
     switches, signals, routes, time, weather, cargo and industry, TRAFFIC.
   - The driver's client: its hands on its train's controls, its own place
     and camera (decision 5; until then this draft gave the owner's client
     its train's motion).
   - Anything else from anyone else is refused by the server.
3. **Versions instead of events.** A train's structure has a version; every
   per-car package carries it and one for an older version is dropped.
   Lights, sounds and doors go as a numbered state: on a change and whole
   every few seconds. Looped sounds stop by themselves without a refresh
   (a lease); the horn is a state "held", not an event.
4. **The server keeps everything and serves joiners.** A new player, one
   coming back or one coming within range gets the whole state from the
   server, never by asking the owner. The server is the one place to read
   the truth from.
5. **One clock.** The server gives its time; clients estimate their offset
   by the ping. Motion carries a server time stamp: remote trains draw
   smoothly, and the server judges a contact with both trains at the same
   moment, not from copies of different ages.
6. **Two trains meeting.** The server computes both (decision 5), so it
   finds the contact itself, in the tick's serial phase, and decides:
   coupling, a bump or a push. (Until 2026-12-13 proposed: from both
   clients' motion with 1–2 s of history.)
7. **Nobody's cars** (standing cars cut off and pushed: nobody runs them
   honestly now): the server runs them as it runs every train (decided with
   5; the other way, the pusher owning them for a while, dropped).
8. **A handover** changes only whose hands work the train: its state stays
   on the server, nothing is copied between clients (now it is guesswork by
   car uids). Still a transaction: asked, confirmed by the new driver, the
   journal says why.
9. **Switches: a request with an answer**: "accepted" or "refused, why",
   with the switch's version. A client may show the throw at once but takes
   it back on a refusal. The round-robin re-send gives way to a digest: the
   client compares and asks only for what differs.
10. **Logging in and coming back.** A session token in place of "the same
    nick takes the user's trains over", later a password or a Discord login.
    A link lost for a few seconds comes back to the same session; the train
    stands or the server runs it meanwhile.
11. **Roles and rights**: player, helper, dispatcher, admin, observer. The
    server checks every request by role; the dispatcher's console is a
    client like any other with its own role.
12. **Checks on the server**: a client's hands on a train it does not
    drive, on a control its cab lacks, a request beyond its role. Refused
    with a journal line: not an anti-cheat, a guard against a client's bugs.
    (With motion on the server the old checks of positions and
    accelerations are not needed.)
13. **Transport**: a ping every 2 s and a time-out; bounded queues; two
    channels, a reliable one for requests and structure and a "latest only"
    one for motion; far trains' motion goes less often (interest
    management). Car and train numbers are 64-bit (item 1), no count is
    capped by a field's width.
14. **openRTS's own message format**: tagged fields, so a new field does not
    break an older reader (many decoders now drop a package with trailing
    bytes). One protocol revision in the hello; a mismatch is refused with a
    plain message.
15. **The server's decisions in sight**: every decision in the journal with
    its reason ("coupling 12+15: 12 takes 15 in, because …"); a replay from
    the packet dump (the dump exists); an in-game overlay with ping, losses
    and queues.
16. **Tests without people**: headless bot clients over the real protocol
    and sockets (refinement 7), through a link that drops, delays and
    reorders packets: they connect, drive, couple, take snapshots and
    reconnect, so a network release is checked before a game with testers;
    the same bots are the benchmarks of the scale.

## Who computes physics (decided 2026-12-13)

The aim: a world of its own (as Rust or Unturned), driving without a
dispatcher (an algorithm, maybe an LLM on top), freight, passengers and
shunting, with 3 000 to 15 000 cars on the map; later electrics down to
single wires, as Metrostroi does.

**Measured** (2026-12-13, `openrts-coupler-run`, one core of a Ryzen 9800X3D,
the tool's own locomotive, openRTS's couplers with their substeps and the
air brakes, the train step 0.05 s): 3.4 µs per car per step with 62 cars,
2.2 µs with 302 cars, the tool's own watching and files included. One core
keeps about 23 000 moving cars in real time. Most of a world's cars stand,
asleep, at no cost; a real server's extras (the route's track, contacts,
the network) are guessed at two to three times that.

**What follows.** The cars' dynamics is not what limits a world of 15 000
cars. With traffic and nobody's cars the server computes most of the
world's motion anyway; letting clients compute their own trains saves
little and keeps every fault of two authorities.

**Decided** (the user, 2026-12-13).
- The server computes every train's body: dynamics, couplers, air along the
  train, contacts, couplings and cuts.
- The "brain" (cab, controls, electrics, a DLL) runs on the server too, as
  Metrostroi's systems do (as far as known: on its server). The client moves
  handles and switches at once for the hand's feel, and smooths its own
  train's motion; lamps and needles follow the server's state, one round
  trip later.
- The modules are written to run on either side (their state serialisable,
  a fixed step), so the brain can move to the driver's client later if the
  cab's delay is felt.
- RTS's x86 locomotive DLLs run in the server's DLL hosts (Windows);
  native modules (C++, Luau) run anywhere.

**Threads, from the start.**
- From step 1 every piece of state has one owner: an island (its trains),
  the world (switches, signals, routes), a connection. No global mutable
  state; a change across owners goes as a command into a queue, applied in
  the serial phase. A test steps the islands in a shuffled order and wants
  the same result, so turning the threads on (step 4) changes nothing.
- A train (cars joined by couplers) is an island, stepped as one job; the
  islands run in parallel on a job system.
- Each tick in phases: inputs; islands in parallel, reading the world (switches,
  signals) as it was at the tick's start, writing their wishes to queues;
  then one serial phase for contacts, couplings, cuts, switches and
  signals; then the clients' updates encoded in parallel.
- A train's electrics and train wires live inside its island: no locks.
- One Luau VM per train (Luau's VMs are independent), so scripts run in
  parallel too, not in one game thread.
- Standing trains sleep; far trains may later step as one rigid body.
- Updates go to each player for the trains near him; far ones less often.

**Scale** (decision 6).
- Aimed at 64 players and 15 000 cars on the map, some 500 trains moving:
  by the measure two to four of the server's cores with room to spare.
- Built for 256+ players and 30 000+ cars without rewriting the core or the
  protocol: nothing in either assumes the smaller numbers.
- A session of 2–8 players costs little: one participant's PC runs it in
  his game, the same server core as the dedicated server's (one core, a
  library behind both).
- The active trains, the replication rates, the worker threads and the
  connection limits are settings. How far a server goes is measured by
  benchmarks (the headless bots of item 16), not set by the protocol.

**Open.** The dispatcher algorithm.

## State ownership (decided 2026-12-13)

Requirements for the server's simulation, from step 3 on; the threaded
tick of step 4 rests on them. None of them is met yet: the server's tick
changes trains, cars and the infrastructure from wherever it stands.

1. **One owner per mutable object.** Every object that changes (a train,
   its cars, a switch, a signal, a route, a section's occupancy, a
   station's interlocking) has exactly one owner at a time: the train's
   island, the interlocking, the session. Only the owner writes it.
2. **Commands between owners.** One owner changes another's object only by
   a command to it (a coupling asked of the trains' islands, a switch
   asked of the interlocking, a train's occupancy told to the
   infrastructure), never by writing it directly.
3. **Commands in their phase.** Commands are collected during a phase of
   the tick and applied in a set phase of the simulation (for example:
   inputs, trains' physics, contacts and couplings, infrastructure,
   outputs), each in a fixed order, so a command's effect does not depend
   on when in the phase it was made.
4. **Independent islands in any order.** The result of a tick does not
   depend on the order in which independent islands (trains that do not
   touch each other) are stepped: the same inputs give the same state
   whatever the order or the number of threads.
5. **Couplings and cuts move cars, not their identities.** A coupling or a
   cut changes which train (island) owns the cars and nothing else: every
   car keeps its lasting number (`TrainCar::lasting`), its state and its
   history across it; the trains' structure versions grow.
6. **The infrastructure apart from the trains' tasks.** The global state of
   the infrastructure (switches, signals, routes, occupancy, the
   interlocking) is never written directly from the parallel tasks that
   step the trains; those tasks read a snapshot of it and send commands,
   which the infrastructure's own phase applies.

## How to get there (proposed)

Protocol v2 is made beside the old one; one game never mixes them. Each step
needs a new client and a server restart (the community server runs on the
user's PC).

1. (Built 2026-12-13, `net.md`, "Protocol v2".) The message format and the
   protocol version's negotiation (14); 64-bit identities, writers and
   structure versions (1–3), counts without protocol caps; the headless
   bots over the real protocol (16), the measure of every step after. The
   state's owners laid out for threads moved to step 3.
2. The server's whole state for joiners, and the clock (4–5); interest
   management from here on.
3. All motion on the server: the driver's client sends its hands, moves
   them at once and draws its own train smoothly from the server's state;
   couplings, contacts, nobody's cars and handovers on the server (6–8). It
   grows from what works: the server runs trains already
   (`--server-runs-trains`, the engineer of v0.71.0).

   Done when (none of it done yet; the first three moved here from step 1):
   - every mutable object has one owner, and the server's tick changes
     another owner's objects only by commands applied in their phase
     ("State ownership", 1–3);
   - a test steps the same world with its independent islands in shuffled
     orders and gets the same state, bit for bit ("State ownership", 4);
   - the infrastructure is written only in its own phase, never from the
     trains' steps ("State ownership", 6);
   - couplings and cuts are made on the server and move cars between
     islands keeping their lasting numbers and state; the clients no
     longer change trains' structure ("State ownership", 5);
   - per-car packages carry the structure's version; cargo has its writer;
   - all motion on the server for every train, the driver's client sending
     its hands; the bots measure it over a slow link.
4. The threaded tick: islands on a job system, the phases, sleeping trains,
   one Luau VM per train; one server core for the listen and the dedicated
   server.
5. Switches, logins, roles, checks, transport, tooling (9–13, 15), in the
   order the games show they are needed.

## Open questions

- The dispatcher algorithm (an LLM maybe on top).
- How the cab's brain splits into modules that run on either side: train
  logic, the user's craft (`net-authority.md` §9 step 4, the player's train
  on the server, is now decision 5).
- The user's further questions (to come).
