# Component pneumatics: the new brakes' first stage

Status, 2026-12-14: the architecture and the test plan; the library's
core with level 1, and its moving parts with the 395 built of them and
level 2, are done (see "Level 1 results" and "Level 2 results").
Experimental, not yet in the trains, off by default. The old model ("realistic air", `simulation/src/realistic_air.cpp`,
[train.md](train.md)) stays the stable default.

The user decided on 2026-12-14 to begin the new brakes architecture with
a general pneumatic solver, not just a physical driver's valve 395. Other
driver's valves, distributors and brake systems, foreign ones included,
are to be built on the same solver later.

## Why

Testers rejected fitted limits in the old model (2026-12-13). Two
examples: the plateau and the 0.5 atm/s rise of a valve held in I. The
old model lumps the brake pipe into one volume per car. It cannot give
the measured push tables or the brake wave without such limits, so each
mismatch was closed with a number. What the old model computes
physically and what is fitted:

- **Physical:**
  - the pipe air's inertia and friction;
  - the orifices of the end cocks, of position VI and of the I channel;
  - the 483's chambers and holes (Krylov);
  - the 292's КДР;
  - the 305's release orifices.
- **Fitted:**
  - the laminar resistance;
  - the 395 relay's gain and feed;
  - the hose joints' wear factor;
  - the auxiliary reservoir and control chamber time constants;
  - the 292's plug rates;
  - the accelerator;
  - the emergency wave speeds (290 and 190 m/s);
  - the equalising reservoir's rates;
  - the position I table and its rise limit;
  - the brake force ×1.3.

Old-model runs also showed a slow service wave. In a 70-car freight
train, 0.75 atm out of the equalising reservoir drops the tail pipe by
0.16 atm in 12 s and by 0.38 atm in 36 s. At 36 s the tail cylinder is at
0.81 atm while the head's is at 1.62.

## Requirements (the user's, 2026-12-14)

1. A separate library, independent of the renderer, the network
   transport and the interface.
2. Reservoirs, pipes, orifices, valves, pistons and connections as
   reusable components.
3. Conservation of the air's mass, SI units, compressible flow modelled
   correctly.
4. A distributed brake pipe model. Its convergence is checked in the
   space step and in the time step.
5. The numerical solver's own step inside the simulation tick.
6. Compatible with the state ownership model and the server simulation
   of [protocol v2](net-protocol-v2.md).
7. The testers' notes and measurements are reference tests, not
   artificial limits.
8. The origin of every physical parameter, the assumptions, and what
   needs empirical calibration are documented.
9. Comparison plots of the old and the new model are built
   automatically.
10. Performance is checked with many long freight trains.
11. The new model is switched on experimentally per server or per
    single-player simulation. The old one stays the default.
12. The coupler swing break limits (v0.74.0) are provisional. Their tests
    are repeated after the new pneumatics is validated.
13. The brake force factor ×1.3 is investigated separately and not
    removed blindly.
14. Testers can check the physical model and its parameters, not only the
    end results.

## Architecture

### The library

- `pneumatics/` (sources) and `include/openrts/pneumatics/` (headers),
  CMake target `openrts_pneumatics`, namespace `openrts::pneumatics`.
- Depends on the C++ standard library only: no renderer, network, UI,
  Luau, track or train. `openrts_simulation` depends on it, not the other
  way round.
- Three kinds of data, kept apart:
  - **Definitions.** Immutable component parameters, shared by every car
    of a type. A definition knows nothing about a running train.
  - **Topology.** Which components exist in a network and how their ports
    connect. It changes only by a command applied between ticks (see
    "State ownership").
  - **State.** Plain arrays of numbers: the air mass in each volume, the
    mass flow through each pipe face, piston positions and velocities, a
    selector's position. It is serialised as it is, and nothing else is
    needed to resume a network.

### Units and conventions

- Inside the library everything is SI: absolute pressure in Pa, mass in
  kg, mass flow in kg/s, volume in m³, length in m, time in s,
  temperature in K, force in N.
- Gauge pressure is computed only at the boundary. Helpers convert to
  kgf/cm² (the technical atmosphere, 98 066.5 Pa, the "atm" of Russian
  gauges and of the old model), bar, MPa and psi. The atmosphere is
  101 325 Pa unless a scenario sets another value.
- A flow's sign is "from port a to port b". Each component documents its
  ports.

### Components

Each component has ports, a definition (parameters) and state slots. The
first set:

- **Volume.** A fixed volume `V`: air mass `m`, temperature `T`,
  pressure `p = m R T / V`. A **variable volume** has
  `V = V_dead + A·x`, with `x` a piston's position (a brake cylinder, a
  diaphragm's chamber).
- **Atmosphere.** A boundary at a fixed pressure and temperature.
- **Orifice.** Compressible flow through a restriction. Two
  parametrisations:
  - *Nozzle.* Discharge coefficient `Cd` and bore `d`, isentropic flow
    with choking below the critical pressure ratio (κ = 1.4).
  - *ISO 6358.* Sonic conductance `C` and critical pressure ratio `b`,
    as valve catalogues give them (a route for foreign equipment).

  Near equal pressures both laws are blended into a linear (laminar)
  law. Without it the flow's slope is infinite there and small volumes
  ring. The blend's width is a numerical parameter, documented and
  checked against the tests below. ISO 6358-3 also has a laminar region.
- **Pipe.** A distributed line split into cells: inner diameter,
  length, roughness, its cells' length (see "Convergence"). Hoses are
  pipes of their own diameter and length. A bend, a coupling or a cock
  adds a local loss `ζ` at a face. Friction uses the Darcy factor:
  `64/Re` when laminar, Haaland's (or Colebrook's) formula with the
  roughness when turbulent, blended between.
- **Connection (hose coupling).** Joins two cars' pipe ends through two
  end cocks. It may leak, as a worn coupling does: an orifice to the
  atmosphere. An uncoupled hose with an open cock is an orifice to the
  atmosphere.
- **Piston / diaphragm.** A moving element:
  - areas facing chambers (each a variable volume or a fixed one);
  - a spring with a rate and a preload;
  - static and sliding friction;
  - stops;
  - viscous damping;
  - optionally a mass.

  Without a mass it moves at the speed its unbalanced force over the
  damping gives once the force exceeds static friction. This is an
  over-damped first-order model, stable with the solver's step. It is
  usual for brake valves, whose diaphragms weigh little.
- **Seat valve.** An orifice whose area follows a piston's position: the
  curtain area `π·d_seat·lift` up to the port's area, with an opening
  offset (overlap). A **spool port** does the same for a slide valve.
- **Selector.** A rotary valve moved by a hand or a command (the driver's
  valve's handle, a cock). Each position opens a set of channels; a
  channel is an orifice whose area comes from the position's table.
- **Check valve.** One-way, with a cracking pressure.
- **Assemblies.** A pressure regulator (the 395's reducer), a flow
  regulator (the 395's stabiliser), a relay valve, a distributor, a
  driver's valve: each is a named graph of the components above, with
  its own ports. A car's pneumatics is itself an assembly: its pipe
  cells, hoses, end cocks, branch pipe, cut-out cock, distributor,
  reservoirs and cylinder.
- **Commanded elements**, for later stages: electro-pneumatic valves
  (ЭПТ, the ЭВР 305's), a compressor with a governor, valves a DLL or a
  Luau module drives. They take commands from their owner (the train's
  brain) and nothing else.

### Equations

- **Lumped volumes.** Mass balance: `dm/dt = Σ q_in − Σ q_out`.
  Isothermal at the volume's temperature (assumption A1).
- **Pipes.** One-dimensional isothermal flow with friction, on a
  staggered grid: masses in the cells, mass flows at the faces.
  - Mass in cell i: `dm_i/dt = q_(i−½) − q_(i+½) + q_branches`.
  - Momentum at face i+½: `dq/dt = A (p_i − p_(i+1)) / Δx` minus the
    momentum flux's difference (`q²/(ρA)`, upwinded) minus friction
    `f q|q| / (2 D A ρ)` minus the local losses `ζ q|q| / (2 A ρ Δx)`.

  The isothermal speed of sound `c = √(R T)` is about 290 m/s at 20 °C.
  It is a result of the model, not a parameter. The cars' branches and
  volumes slow a wave further, as they do in a real pipe.
- **Mechanics.** For each piston the forces: the pressures over its
  areas, the spring, friction, the stops. Massless pistons follow the
  damped law above; pistons with a mass are integrated semi-implicitly.

### The solver's own step

`Network::advance(tick)` is called once per simulation tick (`train_step`,
0.05 s). It splits the tick into `n` equal sub-steps. `n` is the smallest
count that keeps:

- the pipe's Courant number `(c + |u|)·dt / Δx` at most 0.8, and
- each piston's travel per sub-step at most a set share of its stroke.

`n` depends only on the topology, the parameters and the state, never on
wall time, so a run is reproducible.

Each sub-step:
1. Pistons move from the last pressures. Valve and channel areas follow.
   - Taken linearly implicitly: a piston's spring, the air in the volumes
     it moves (`A_face·A_volume·γ·p/V`), and its own valves (the flow a
     move would add, over the sub-step). Without the last, a relay on a
     small chamber (the brake pipe's head cell) slams its valve open and
     shut.
   - The sub-steps follow the pistons' whole travel over a tick (one going
     stop to stop each sub-step ends the tick still), remembered a few
     ticks.
2. Pipe face flows are updated: the pressure gradient and the artificial
   viscosity explicitly, friction and local losses implicitly per face (no
   system to solve).
   - **Artificial viscosity.** It is linear, von Neumann and Richtmyer's.
     A pipe cell gets an extra pressure `−α·c·(line outflow − inflow)/A`
     (α = 0.3). It works as a diffusion of `α·c·Δx`: it damps the staggered
     scheme's ringing behind a steep front, vanishes as the cells shrink,
     and is zero in a steady flow. It narrows the stable Courant number by
     `α + √(α² + 1)`.
   - It must be explicit. Its own share taken implicitly, with the
     neighbours' explicitly, also divided the pressure's push. The wave then
     went at `c/√(1 + 2·α·Courant)`, 14 % slow.
3. Each car's lumped subsystem (its device volumes, plus its pipe cells'
   masses with the face flows of step 2 held) is solved linearly
   implicitly: one Newton step of backward Euler on a small dense matrix
   (a car has a few to about fifteen nodes). Small, stiff chambers behind
   wide holes are stable at the pipe's step.
   - Each orifice's slopes are taken at least as the secant's,
     `q/(p_a − p_b)`. A choked flow's tangent does not see the downstream
     side rise, so one Newton step carried a small chamber past the equal
     pressure. With the secant's slopes backward Euler cannot cross it, and
     at the fixed point the flow is still the law's.
4. The masses are updated from the flows. Every flow takes from one side
   exactly what it gives the other, so the network's air mass changes
   only through the atmosphere and the sources. A test checks this to
   rounding.

**Sleep.** A car's subsystem whose flows and piston speeds stay below
thresholds for a set time sleeps. A train's network sleeps when all of
its parts do. A changed input (a handle, a cock, a command) or a waking
neighbour wakes it. Sleeping parts cost nothing, as standing trains cost
nothing in the dynamics.

### Thermodynamics and other assumptions

Each assumption gets a test that bounds its error, or a note why none
exists yet.

- **A1, isothermal air at a set temperature** (20 °C by default, the
  scenario's or the weather's later). A long, thin steel pipe trades heat
  with its walls quickly compared with braking times. Reservoirs emptied
  fast (emergency) cool, and their pressure dips for seconds before the
  walls warm the air back. The state already keeps a temperature per
  volume, so a polytropic or heat-transfer model can be added later. A
  test compares a blowdown under A1 with the adiabatic one, so the size
  of the error is known.
- **A2**, dry air as an ideal gas (R = 287.05 J/(kg·K), κ = 1.4). No
  humidity, condensation or ice.
- **A3**, one-dimensional flow in pipes: the friction factor from
  correlations, local losses as `ζ`.
- **A4**, an orifice's discharge coefficient constant (or per its data).
- **A5**, pistons and diaphragms are rigid bodies with linear springs and
  Coulomb plus viscous friction. Rubber's hysteresis is not modelled.
- **A6**, a car's pneumatic geometry comes from its type's assembly. Per
  car scatter (pipe roughness, leaks, valve friction) comes from the
  train's condition, as the old model's does.

### State ownership and the server (protocol v2)

These follow from [State ownership](net-protocol-v2.md#state-ownership-decided-2026-12-13):

- A train's pneumatic network belongs to the train's island. Only that
  island's step writes it, and it touches nothing outside its network.
- Each car's part of the network (its pipe cells, hoses, devices and
  their state) belongs to the car and moves with it. A coupling or a cut
  rebuilds the island's topology from the cars' parts in the serial phase
  and carries every component's state by the car's lasting number and the
  component's id within the car's assembly. No car's air is reset by a
  coupling.
- A hose coupled or uncoupled, an end cock turned, a cut-out cock, a
  handle moved by a client: each is a command applied in its phase,
  never a direct write from another owner.
- No global mutable state: definitions are immutable and shared, caches
  are per network. Fixed sub-steps and a fixed order inside a network:
  the same inputs give the same state whatever the thread or the order of
  islands. A test steps islands in shuffled orders.
- The state serialises as it is (save, snapshot, a network transfer of a
  train between servers later). Clients get the values they show (the
  pipe, reservoirs, cylinders, the equalising reservoir) in the server's
  updates, as now. The full state stays on the server.

### Parameters and their origin

- Every parameter is a value with a unit and an origin, in one of five
  classes:
  1. *passport or drawing*;
  2. *textbook or norm*, with the book and page or the norm's clause;
  3. *a tester's estimate*;
  4. *the old openRTS model (a fit)*, kept only for comparison;
  5. *needs calibration*: which measurable effect calibrates it, and
     against which reference test.
- The device data are files a tester can read and change without a
  rebuild (a mod folder may override them). The format is chosen at the
  implementation stage, together with how the stock rules give types to
  cars.
- `openrts-pneumatics describe <device>` prints every component, its
  parameters, units and origins.
- `docs/pneumatics.md` keeps the table of origins for the shipped
  devices. The research behind it (Krylov's textbook, the testers' notes,
  the open sources) is summarised there with references.

### Integration in openRTS

- A third brake model next to `rts` and `realistic`: `physical`
  (experimental). Its adapter in `openrts_simulation` takes the old
  `RealisticAir`'s place in the train: step, cut, join, reverse, save and
  restore. It fills the same `CarState` fields (pipe, auxiliary
  reservoir, control chamber, cylinder, equalising and main reservoir, in
  atm), so the cab, gauges, DLLs, F5 and the network see no difference.
- Switched on in single player in the Train window ("Pneumatics: stable /
  physical (experimental)") and on a server in its settings, for every
  train it runs. The old model stays the default in both.
- The engines' demands (the driver's valve's handle, the independent
  brake, ЭПТ, a DLL's vent) reach the new model the way they reach the
  old one: the train's brain sets the selectors and commanded valves.

## Test plan

### Evidence classes

Every expected value in a test carries its class. The user set the
classes on 2026-12-14:

1. Real measurements and normative data.
2. Testers' expert estimates.
3. Results of the old openRTS model. These are only for comparison and
   are never a reference for the new model's physical accuracy.
4. Assumptions and unconfirmed values.

A test passes or fails only on classes 1 and 2. Class 3 is plotted next
to the result. Class 4 is reported as a note.

### Level 1: numerical verification

Analytical solutions and conservation, no brake data:

- Mass conservation to rounding over long runs with couplings, cuts and
  cocks turned.
- An orifice against the isentropic formula, choked and unchoked; ISO
  6358 against its formula.
- A reservoir emptied through an orifice against the closed-form
  isothermal solution, and against the adiabatic one (bounds A1).
- A frictionless pipe: a step's front arrives at `L / c`, and a closed
  end doubles it.
- Joukowsky's step `Δp = ρ c Δu`.
- Steady laminar flow against Hagen–Poiseuille; steady turbulent flow
  against Darcy–Weisbach with the same factor.
- **Convergence in space.** The same 1 km pipe and a 70-car train with
  cells of 14, 7, 3.5, 1.75 and 0.875 m. Compared with the finest:
  - the front's arrival time;
  - pressure against time at the head, the middle and the tail;
  - the observed order of convergence.

  The default cell size is the coarsest whose error stays below 1 % of
  the arrival time and 0.01 kgf/cm² of pressure. These criteria are
  proposals, to agree with testers.
- **Convergence in time.** At the default cell size, Courant numbers 0.8,
  0.4, 0.2 and 0.1 give the same results within the same bounds.
- Determinism: the same scenario twice, and islands in shuffled orders,
  give bit-identical states.
- Sleep: a train charged and standing sleeps, and wakes on a handle
  moved or a cock turned with no jump.

### Level 1 results (2026-12-14)

`tests/pneumatics_test.cpp`, `openrts_pneumatics_test`.

**Orifices.** The nozzle law matches two textbook forms of the choked flow
to 1e-9 and the unchoked formula to 1e-12. ISO 6358 matches its formula.
The slopes match finite differences in the choked, unchoked and laminar
ranges.

**A 20 l reservoir from 6 to 3 bar abs through 2 mm.**
- Isothermal: 31.77 s, against 31.74 s for the closed form (0.09 %).
- Adiabatic, no wall heat: 23.85 s, against 23.83 s (0.09 %).
- So assumption A1 empties a reservoir 1.33 times slower than an
  adiabatic one in a fast discharge. A1 is an upper bound on the time.
  Which reservoirs need a heat model with a finite wall conductance (to
  calibrate, class 5) is decided at level 2 against the norms' times.

**Mass.**
- A network of reservoirs, a pipe, orifices and an adiabatic volume
  drifts by 1e-15 kg in 60 s with openings changed on the way.
- No mass is ever clamped at the floor.

**Frictionless 1 km pipe, 1 m cells.**
- The front arrives in 3.4468 s against `L/c` = 3.4473 s (0.015 %).
- The flow behind it matches Joukowsky's `A·Δp/c` to six digits.
- The closed end doubles the step.

**Steady flows.**
- Laminar (4 mm × 10 m): matches isothermal Hagen–Poiseuille to six
  digits.
- Turbulent (32 mm × 100 m, 6 → 5.8 bar): matches the isothermal friction
  law with Haaland's factor to six digits.
- The momentum's convective term, left out (A3), would change that flow
  by 0.05 % at Mach 0.03.

**Convergence in space.** A 1 km pipe whose head is let down from 5.0 to
4.5 atm at once, its end closed, 30 s. Compared with 0.875 m cells:

| Cell | Tail arrival error | Max error | RMS error |
|---|---|---|---|
| 14 m | 0.58 % | 0.044 atm | 0.0058 atm |
| 7 m | 0.09 % | 0.024 atm | 0.0024 atm |
| 3.5 m | 0.07 % | 0.017 atm | 0.0011 atm |
| 1.75 m | 0.07 % | 0.009 atm | 0.0005 atm |

- The observed order is 1.14 to 1.26: first order, as the artificial
  viscosity and a step input give.
- The maximum errors come from the moments the front passes. An
  instantaneous step is harsher than a relay valve's.
- The default cell is proposed at 3.5 m, four a 14 m car. It is to be
  confirmed with testers and against the performance of level 6.

**Convergence in time.** At 3.5 m cells, Courant numbers 0.8, 0.4 and 0.2
stay within 0.009 atm of 0.1.

**Determinism and state.** The same run twice is bit-identical. A state
taken by a network of the same topology goes on bit-identically.

**Sleep and stiffness.**
- Two volumes level out and sleep after 8 s; an opening wakes them.
- A 0.05 l chamber behind 5 mm from 20 l fills at the 0.05 s tick in one
  sub-step with no overshoot.

### Level 2: components

Each device on a test bench (its own ports to fixed volumes) against its
norms and data:

- The 395:
  - the equalising reservoir's rates in V, Va and VI;
  - II holding the set pressure;
  - the stabiliser's rate eliminating overcharge;
  - the relay's sensitivity and its feed capacity at a given leak;
  - I with its full opening to the main reservoir;
  - III and IV.
- The pipe of one car: its volume, its steady resistance at a flow.
- A distributor (later stages): its sensitivity to the pipe's rate
  (applies at a set rate, stays put at the softness rate), its cylinder
  filling and release times, its modes.

### Level 2 results (2026-12-14)

`tests/pneumatics_test.cpp` checks the parts, `tests/pneumatics_devices_test.cpp`
the 395 (`openrts_pneumatics_test`, `openrts_pneumatics_devices_test`).

**The parts.**
- **Brake cylinder.** A 356 mm cylinder fills from 78 l. Its piston goes
  out once, to the shoes. The air is kept to rounding while the volume
  grows, and both volumes end at the closed form.
- **Piston on a spring.** It settles at its force balance to 0.1 %
  without overshoot, at both 50 kN/m and 500 N/m. Static friction holds
  it while the force is below it.
- **Feed valve** (a diaphragm on a poppet). Without friction it settles
  at its set pressure. With friction it sticks and slips within its band,
  `2·friction/area`, as a real one does.
- **Handle and check valves.** A handle's channels open by position. A
  check valve stops at its cracking pressure and passes nothing
  backwards.
- **State.** Pistons and handles are in the state: a run repeats bit for
  bit, and a handed state goes on bit for bit.

**The 395 on the stand.** This is the norms' stand:
- a 20 l УР inside the valve;
- a 55 l reservoir standing for the brake pipe;
- the main reservoir held at 8.5 kgf/cm² (a 1000 l one for the
  throughput).

Pressures are in kgf/cm².

| Check | Reference | Class | Result |
|---|---|---|---|
| II from 0: the УР to the charging pressure | 30–40 s, [К] pp. 304–305 | 2 | 35.8 s |
| II from 0: the brake pipe while the УР charges | diagram, [К] p. 108: 7.6–7.7 from 6 s to 34 s, back at 39 s (read off) | 2 | 7.54 / 7.45 / 7.62 at 6 / 20 / 34 s, back at 38.9 s |
| I from 0 | ≈30 s, not slower than II | 3 | 30.9 s |
| V: the УР down 1.0 | 4–6 s, [К] pp. 102, 305 | 2 | 4.8 s |
| IV after V: the УР warms back | +0.2–0.3 after a full service, [К] pp. 102–103 | 2 | +0.21 in 60 s after −1.0 |
| VA: the УР down 0.5 | 15–20 s, [К] pp. 103, 305 | 2 | 18.5 s |
| II: an overcharge 6.0 → 5.8 | 80–120 s, [К] pp. 305, 337 | 2 | 83.8 s |
| II: from 6.3, 5.7 → 5.5 | 80–120 s, ПТО-2014 | 1 | 97.1 s |
| II, IV: a 2 mm leak | at most 0.15 off, [К] pp. 304–305 | 2 | 0.06 |
| II: a 5 mm leak | at most 0.15 off, ПТО-2014 | 1 | 0.06 |
| Throughput: 1000 l from 6.0 to 5.0, the pipe open | 9–12 s, ПТО-2014 | 1 | 10.7 s |
| III with a 1 mm leak | not fed; the УР follows the pipe down, [К] pp. 100, 102 | 2 | pipe 4.47, УР 4.50 after 60 s |
| VI: the first second | at least 0.8 (the distributors' emergency rate), [К] pp. 132, 154 | 2 | 2.0 |
| VI: 5.0 → 2.5 | at most 3 s, ПТО-2014 | 1 | 1.35 s |

The whole device test runs in 0.07 s.

Notes:
- **A1 does not hold for the УР.** VA meets its norm only if the УР's
  air cools as it is let down. The textbook says the same: 5–9 °C at a
  step, 17–19 °C at a full service, and the pressure rises back on lap.
  The УР therefore keeps the energy equation, with a wall conductance of
  3 W/K (about 30 s). The rise on lap after V comes out of it: +0.21 in a
  minute after a 1.0 reduction.
- **The structure matters, not only the numbers.** The feed valve
  watches the УР, as the textbook draws it, and hole Г lies between УК
  and УР. With these, the brake pipe's plateau while the УР charges from
  nothing comes out at the diagram's height and length, with nothing fit
  to it. The УК's volume (0.5 l) is a guess; the plateau hardly depends
  on it.
- **Who lets what down.** V and VA let the УР down (choke 8, hole 22),
  and the УК follows through Г. VI empties the УК (Ат2) and the pipe.
- **Files come later.** The 395's numbers are still a C++ structure
  (`DriverValve395Def`). The files a tester can edit, and
  `openrts-pneumatics describe`, come with stage 4.

#### The 395's parameters

The classes are those of "Parameters and their origin":
- [К] is V. I. Krylov and V. V. Krylov, "Автоматические тормоза
  подвижного состава", 1983 (pages by the book);
- ПТО-2014 is the current rules for brake maintenance.

| Parameter | Value | Class | Source; what calibrates it |
|---|---|---|---|
| УР | 20 l | 1 | [К] p. 90 |
| УР's wall conductance | 3 W/K | 5 | VA's time; the УР's rise on lap after V |
| УК (over the piston) | 0.5 l | 5 | the plateau while the УР charges (hardly sensitive) |
| Hole Г, УК ↔ УР | 1.6 mm, Cd 0.7 | 1 | [К] pp. 99–100; II charging, 30–40 s |
| I: main reservoir → pipe | 16 mm (≈200 mm²), Cd 0.7 | 2 | [К] p. 98 |
| I: main reservoir → УК, hole 2 | 5 mm | 1 | [К] p. 101 |
| II: feed valve → УК; УК → stabiliser | 3 mm; 2 mm | 5 | not limiting |
| III: hole 9, channel К | 4 mm, 3 mm | 1 | [К] p. 101 |
| III: the check valve's cracking | 0.005 | 5 | III feeds no leak |
| VA: hole 22 | 0.75 mm, Cd 0.85 | 1; Cd 5 | [К] p. 103, countersunk to 1.5 mm; VA 15–20 s |
| V: choke 8 | 2.3 mm, Cd 0.7 | 1 | [К] p. 102; V 4–6 s |
| VI: pipe → air (channel 16, Ат1) | 12 mm | 4, to 5 | the old model's; ПТО-2014: 5.0 → 2.5 in at most 3 s |
| VI: УК → air, Ат2 | 5 mm | 1 | [К] p. 101 |
| The equalising piston | 100 mm | 5 | no drawing found; a search snippet says 100 mm |
| Its friction, static / sliding | 20 / 15 N | 5 | it must move at 40 N on the stand, [К] p. 305; the leak norms |
| Its damping; centring spring | 300 N·s/m; 2000 N/m | 5 | — |
| Supply valve | port 10.1 mm (≈80 mm²), Cd 0.9 | 2; Cd 5 | [К] p. 98; the throughput, ПТО-2014 |
| Exhaust valve (Ат3) | 8 mm | 5 | the pipe following the УР in V |
| The valves' lap; stroke | 0.2 mm; ±3 mm | 5 | — |
| Feed valve's diaphragm | 78 mm | 1 | [К] p. 98 |
| Its setting | 5.0 | the train's charging pressure | [К] p. 342; ПТО-2014 |
| Its spring; its port | 30 kN/m; 2 mm | 5 | sensitivity 0.005 MPa, [К] p. 100; the plateau's height |
| Stabiliser's diaphragm | 55 mm | 1 | [К] p. 98 |
| C2 | 0.45 mm, Cd 0.7 | 1 | [К] p. 98 |
| C1's pressure | 0.9 | 5 | the overcharge norms |

### Level 3: reference tests

The catalogue of reproducible scenarios is being collected on
2026-12-14. It comes from the testers' notes and the discussion history,
in a readable form and as JSON5 for automatic runs. Each scenario gives:

- the train: locomotives, cars, masses, loads, brake equipment and its
  condition;
- the initial pressures and the speed;
- the profile and where the train stands on it;
- the driver's actions with exact times;
- what is measured, the expected values and their tolerances;
- the sources (messages, documents, test results) and the simulator's
  version.

Later corrections in the discussion replace earlier conditions, so a
known mistake is not repeated.

Topics:
- charging the pipe;
- service and emergency braking;
- release waves;
- the distributors' softness;
- leaks;
- the 395;
- short pushes of the handle to I;
- the train's longitudinal forces.

`openrts-pneumatics run <scenario>` runs one. It reports each measure
against its expectation and its class, and writes CSV and plots.

### Level 4: old against new

`openrts-pneumatics compare <scenario>` runs a scenario on the old model
and on the new one. It writes a plot per measure (pressures against time
at the head, the middle and the tail, cylinders, the equalising
reservoir), both curves and the reference points with their tolerances.
It also writes an index page of every scenario. The plots are SVG with
no external tools, so they are reproducible on any machine and can be
attached to a report.

### Level 5: results that depend on the pneumatics

- The coupler swing runs (`openrts-coupler-run`, request 2026-12-13-10)
  are repeated on the new model once it passes levels 1 to 3. The swing
  break limits are revised with testers if the swings change.
- **The brake force factor ×1.3.** With the new model's cylinder
  pressures, the brake pressing per axle is compared with the norms, per
  car type. Then it is decided what the factor stood for: low cylinder
  pressure, the files' forces, or the shoes' friction. It is removed or
  kept on that finding, not before.

### Level 6: performance

`openrts-pneumatics bench`:
- N freight trains of 70 to 100 cars;
- some charging, some braking, some releasing, some standing asleep;
- the time per car per tick, the share asleep, the sub-step counts.

The protocol's target is 15 000 cars on the map and about 500 moving
trains on two to four of the server's cores. The pneumatics' share is
measured against the dynamics' (2.2–3.4 µs per car per step on one core).
The default cell size and the sleep thresholds are set with this in view.

### What testers can check

- Every device's parameters with their origins (`describe`).
- Any scenario run with every volume's pressure, every flow and every
  piston's position recorded, not only the gauges (`run --probe all`).
- Their own scenarios and their own parameter values from files, with no
  rebuild.
- The comparison plots with the old model and the reference points.

## Stages

1. Architecture and test plan (this document). Done.
2. The library's core (volumes, orifices, pipes, the solver, sleep) and
   level 1. Done, 2026-12-14.
3. Pistons, valves, selectors; the 395 assembled from them; level 2 for
   the 395. Done, 2026-12-14.
4. The car's assembly with a distributor (483 first, then 292 and 305),
   the adapter in the train, the switch in single player and on the
   server, `compare` and `bench`.
5. Level 3 over the catalogue; calibration of the class-5 parameters;
   level 5 (coupler swings, ×1.3).
6. The testers' review. The new model becomes the default only after it
   passes and testers agree.

## Open questions

- The data format for device definitions and scenarios: JSON5 (the
  scenario catalogue's), Luau tables like the stock rules, or both.
- The convergence criteria (1 % of arrival time, 0.01 kgf/cm²): to agree
  with testers.
- Temperature: the УР needs its energy equation (level 2). Which other
  volumes need it (the distributors' chambers, the cylinders, the
  auxiliary reservoirs in an emergency) is decided at stage 4 against
  their norms.
- Which reference values of the catalogue are class 1 or 2. The
  catalogue marks them.
