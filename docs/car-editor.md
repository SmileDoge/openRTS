# The car editor (plan)

Status: **a plan** (2026-12-25), the code begun with stage 0. It builds on the map
editor's shell and prefabs (`editor.md`, `scene.md`), the consist editor
(`consist-editor.md`, stages 3–5) and the car's components
(`car-architecture.md`).

**The user's idea (2026-12-25):**
- one editor for maps, trains and single cars or locomotives;
- a car edited as a prefab is, with a system of components;
- the outside and the cab both edited, or no difference between them;
- in the plan by all means: inheritance, attach points, parts bound to
  values, hot reload, one undo for every mode, a version in the format,
  the definition apart from the running state.

What is marked *proposed* is this document's own suggestion.

## The idea in one paragraph

A car is a tree of parts. A part has a place and components: a model, a
door, a lamp, a coupler, a gauge. The tree is a prefab, so it has what
prefabs have: parts used again, variants that keep only what differs, one
undo. The cab is a branch of the same tree. The editor shows the tree the
way it shows a map's objects, in the same windows.

## What there is and what is missing

| Needed | There is | Missing |
|---|---|---|
| the definition apart from the state | the definition is read once and never written; the state is components by `CarId` | one file that holds the whole definition |
| components | the scene's for objects, the car's for a running car, mods' in Luau | the car's parts as objects of a tree |
| inheritance | prefabs: nested, with overrides per copy | a prefab made of another one (a variant) |
| undo and redo | one stack for the map and the consists | the car's changes put on it |
| a format's version | in scene files | in a car's file, with migrations |
| hot reload | the project's files, mods | a car's definition while it runs |
| attach points | planned (`consist-editor.md`, stage 4) | all |
| parts bound to values | an RTS cab's controls by its `.sd` and its DLL | a binding made in the editor, without a DLL |
| the check in the game | "Play" | a car put on a track by one press |

## One tree, not four layers

A car has four sides: how it looks, its physics, its systems, what one
does with it. They are **groups in the Inspector**, not the way the car is
built. A pantograph is a model, a hinge, a contact with the wire and a
button at once: split by layers, it would be in four places, and moving it
would mean four edits. So it is one part with several components, and the
Inspector shows them under "Look", "Physics", "Systems" and "Controls".

| Component | On | Holds |
|---|---|---|
| `Car` | the root | the kind, traction, place in the train, the car's numbers (`CarData`, `EngineData`: mass, brakes, traction) |
| `Model` | any part | the mesh, its LODs, when it is drawn (below) |
| `Bogie`, `Wheelset` | their parts | the pivot, the axles, the wheel's radius |
| `Coupler` | each end | the coupling plane, the kind, hoses and cables |
| `Pantograph` | its part | the reach, the side, the current |
| `Door` | its part | the way it opens, its time, which rooms it joins |
| `Light` | its part | what the F12 inspector sets now |
| `Control` | a handle, a button | its positions, what it works (below) |
| `Gauge`, `Screen` | their parts | the value shown, the scale |
| `Seat`, `Camera` | their parts | where one sits, the view and its limits |
| `Sound` | any part | the sound and what it follows |
| `Attach` | any part | a named attach point |
| a Luau component | any part | a mod's own (`mods-api.md`) |

One tree does not mean one mesh: the body, the bogies, the saloon and the
cab stay models of their own, each with its LODs.

## Outside and inside

- **When a part is drawn** (`shown` of `Model`, *proposed*): always; only
  from outside; only from inside. The rest of the tree knows no "inside".
- **When it is loaded:** a branch has its distance. The cab in detail is
  loaded when the player comes near or sits in it, not for the hundred
  locomotives a kilometre away. The distance is measured and set in
  stage 3.
- **One frame for both** is what the rooms need too
  (`car-architecture.md`, step 6): a door between the cab and the outside
  is one door.
- **RTS and MSTS cars** open as they are: the outside shape and the cab's
  are two branches, their nodes shown read-only. Their files are never
  written: changes go to the `.openrts` companion, as now.

## Variants

A base ВЛ80 and its versions: a version's file names its base and holds
only what differs.

- The same overrides as a prefab's copy has: a value, a component, a part
  taken off. New parts may be added too.
- The base changed, every version follows but for its overrides.
- The Inspector marks what differs, with "Back to the base's value" and
  "Put into the base".
- A version may be the base of another. A ring is refused, the way round
  told.
- Overrides are migrated together with the component they change (today a
  prefab's are not: `scene.md`).

## Attach points

A named place with a direction, on a part or on a model's node, so it
moves with it. Used by couplers, bogies, pantographs, extra meshes, loads,
cameras, sounds, passengers' doors.

- Kinds, so that the editor offers only what fits: coupler, bogie,
  current collector, equipment, load, camera, sound, person.
- Coupling planes give the distance between cars; the consist editor and
  the physics read the same ones.
- Shown over the car in 3D and moved with the gizmo.

## Parts bound to values

The part this plan is most worth doing for: today a lamp or a needle lives
because its node has a special name or a DLL moves it.

```json5
{ type: "Gauge", bind: { value: "brakes.pipe", from: [0, 10], turn: [-135, 135] } }
{ type: "Light", bind: { value: "lights.headlight" } }
{ type: "Control", drives: "brakes.driver_valve", positions: 7 }
```

- **The values** are the reflected fields of the car's components and what
  its modules publish, with names, units and ranges. They are picked from
  a list with a search, not typed.
- **What follows a value:** a turn, a move, a lamp's brightness, a text or
  a needle, a sound's variable, shown or not.
- **A control** gives an input to the car's modules. Over the network it
  goes to the server as every cab input does.
- **No graph of blocks.** A scale, a limit and a delay are fields of the
  binding; anything more is a Luau component.
- **In the editor** a slider moves the value, and the part moves with it,
  without starting the game.
- A DLL's switches are values too, so an RTS cab's parts can be looked at
  the same way.

## The file (*proposed*)

`<project>/Trains/TRAINSET/<folder>/<name>.car.json5`, a scene file as a
prefab is:

```json5
{
  format: "openrts-car", version: 1,
  base: "vl80_base.car.json5",
  objects: [
    { id: 1, name: "ВЛ80", components: [ { type: "Car", kind: "electric", mass: 96000 } ] },
    { id: 2, parent: 1, name: "Кузов", components: [ { type: "Model", model: "body.glb", shown: "always" } ] },
    { id: 3, parent: 1, name: "Кабина", components: [ { type: "Model", model: "cab.glb", shown: "inside" } ] },
  ],
}
```

- **Versions:** one migration per step, run at reading. The file is
  written anew only when it is saved. A file newer than the program opens
  read-only, and the editor says so. Fields it does not know are kept.
- **Built form:** the tree is baked into plain tables, as scenes are. The
  game knows neither bases nor overrides.
- **One definition for all:** a thousand equal cars share the definition
  and the models by the file's hash; each has only its own state.
- **In a consist** the car is named as now, by its folder and name; the
  game takes the `.car.json5` when there is one.

## Hot reload

A saved file is built and put in at a boundary between ticks.

- **The look** (a door's place, a lamp, a model): at once.
- **Numbers** (mass, a brake's volume): at once, the running state kept:
  pressures, speeds, positions.
- **The structure** (another number of doors or reservoirs): the state of
  that component begins anew, the others keep theirs, and the log says so.
- Only in the editor and in a single-player game.

## The network

The server runs the trains, so its definition is the truth. *Proposed:*
it tells the hash of each car's built definition; a player whose hash
differs is told which car it is before the game, not by a train that
brakes otherwise.

## The mode in the editor

Three modes: **Map, Consist, Car**. Not five: a prefab opens the same way
a car does, only without a train's components, and "Play" is a button of
every mode.

- The same windows: the tree in "Hierarchy", the car in the "Studio" tab
  the consist editor has, the parts in "Inspector", the files in "Assets".
- Over the picture three switches: "Outside", "Cab", "Cut" (the body half
  transparent).
- Opened by a double click on a car in the consist editor or in
  "Assets", or by "New car from a model".
- "Play" puts the car on a short piece of track, the player in its cab.
- Meshes are made in Blender or another program; the editor puts parts
  together and does not model.

**Checks,** in plain words, a click choosing the part: no coupler at an
end; the length not that of the model; a cab without a seat; a value the
car does not have; a model that is missing; no far LOD on a heavy model.

## Stages

Each is written when the user says so. Stage 0 comes first.

0. **What it stands on, in master:** prefabs, a car's data in the
   Inspector, the consist in 3D.
1. **A car opens.** The mode, the tree of an RTS car, the studio, its
   numbers in the Inspector, changes into the companion.
   **Done when:** a content locomotive opens with its outside and its cab
   in one tree, a changed mass is in the game, and no content file has
   changed.
2. **Parts outside.** Attach points, couplers, bogies, pantographs, doors,
   lamps, moved in 3D; undo for each.
   **Done when:** a coupling plane moved by 10 cm closes the gap in the
   editor and in the game.
3. **The cab.** Seats, cameras, controls, gauges, screens and the
   bindings; the loading by distance.
   **Done when:** a needle and a handle made in the editor, with no DLL
   and no special node name, work in a drive.
4. **A format of its own.** `.car.json5`, bases and versions, migrations,
   the built form, a car in a consist.
   **Done when:** a base and two versions run in one train; the base's
   changed mass is in both, but for the one that has its own.
5. **While it runs.** Hot reload, the checks, "Play" with one press, the
   hash over the network.
   **Done when:** a brake's number changed during a drive acts at once and
   the pressures do not jump.
6. **Rooms and scripts.** The rooms and doors of `car-architecture.md`,
   passengers' places (`passengers.md`), Luau components in the tree.

## Not in the plan

- A mesh editor.
- A graph of blocks for logic.
- An engine of components in general: a map's objects and a car's parts
  use the ones there are.
- Rewriting RTS and MSTS files.

## Questions to the user

1. **A content car as a car of openRTS.** "Make a copy in the project":
   the tree in a `.car.json5`, the models by reference, not copied.
   *Proposed:* yes.
2. **Which file wins,** when a folder has both `.eng` and `.car.json5`.
   *Proposed:* `.car.json5`; the `.eng` stays for RTS.
3. **The first car done whole,** to try the plan on: which one.

## Risks

- **Bindings and DLLs.** A car driven by a DLL takes its values from it; a
  binding may show them, not replace them.
- **Hot reload of the brakes.** Volumes changed under pressure must not
  make air out of nothing: the mass of air is kept, not the pressure, or
  the other way round; to be settled with the brakes' tests.
- **Large trees.** An RTS cab has hundreds of nodes: the tree folds and
  has a search, and only parts with components are shown at first.
