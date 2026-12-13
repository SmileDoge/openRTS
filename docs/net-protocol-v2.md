# openRTS network protocol v2: a draft under discussion

Status: a draft (2026-12-13), not decided and not started. The user is still
asking questions; the plan of `net-authority.md` §9 (steps 0–5) stands until
this one replaces it.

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

## Proposed additions (to discuss)

1. **Lasting identities.** Every car has a number for the whole session (or
   for good, by the save) that does not change at couplings, cuts or
   handovers. A train's number is never reused. Every per-car package is
   addressed by the car's number, not its index in the train.
2. **One writer per field.**
   - The server: a train's structure (its cars and a version), its owner,
     switches, signals, routes, time, weather, cargo and industry, TRAFFIC.
   - The owner's client: its train's motion and visible state (lights,
     sounds, doors, pantographs).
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
6. **Two players' trains meeting: the server decides, this way.** Physics
   and DLLs run on each owner's client, so the server does not move the
   trains. From both trains' motion (with 1–2 s of history) it finds the
   moment of contact and decides: coupling, a bump or a push. Both owners
   get the outcome: equal and opposite impulses, or "coupled, here is the
   new train". Until the answer a client may only stop its train at the
   contact.
7. **Nobody's cars** (standing cars cut off and pushed: nobody runs them
   honestly now). Either (a) the server runs their physics (no DLLs: simple),
   or (b) the pusher owns them for a while and gives them back once they
   stop. Proposed: (a). Open.
8. **A handover as a transaction.** "Hand over", the train frozen, its state
   (DLLs, air) to the new owner, his confirmation, then the train goes on.
   Now it is guesswork by car uids.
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
12. **Plausibility checks on the server**: a jump in position beyond what
    the speed allows, an acceleration out of reason, a car count unlike the
    train's. Refused with a journal line: not an anti-cheat, a guard against
    a client's bugs.
13. **Transport**: a ping every 2 s and a time-out; bounded queues; two
    channels, a reliable one for requests and structure and a "latest only"
    one for motion; far trains send their motion less often.
14. **openRTS's own message format**: tagged fields, so a new field does not
    break an older reader (many decoders now drop a package with trailing
    bytes). One protocol revision in the hello; a mismatch is refused with a
    plain message.
15. **The server's decisions in sight**: every decision in the journal with
    its reason ("coupling 12+15: 12 takes 15 in, because …"); a replay from
    the packet dump (the dump exists); an in-game overlay with ping, losses
    and queues.
16. **Tests without people**: headless bot clients that drive, couple and
    reconnect, with delays and losses injected, so a network release is
    checked before a game with testers.

## Who computes physics (under discussion, 2026-12-13)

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

**Proposed.**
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

**Open.** Brain on the server or on the driver's client; how many players
and trains a server is planned for; the dispatcher algorithm.

## How to get there (proposed)

Protocol v2 is made beside the old one; one game never mixes them. Each step
needs a new client and a server restart (the community server runs on the
user's PC).

1. Identities, writers and structure versions (1–3): the base of the rest.
2. The server's whole state for joiners, and the clock (4–5).
3. Couplings, contacts, nobody's cars, handovers (6–8).
4. Switches, logins, roles, checks, transport, format, tooling (9–16), in
   the order the games show they are needed.

## Open questions

- Nobody's cars: the server's physics or the pusher's (7).
- Whether a player's own train later runs on the server with the client
  predicting it (`net-authority.md` §9 step 4); this touches train logic,
  which is the user's.
- The user's further questions (to come).
