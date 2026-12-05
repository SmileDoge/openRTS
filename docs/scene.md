# Editor scenes: objects and components (design)

Status: a design (2026-12-04), nothing built; the plan and the order of
work are in `editor.md` (2026-12-05). The base the openRTS editors
(the map editor first, then train and cab: `roadmap.md`, `inspector.md`)
keep their data in, and the way that data goes to a file and back. The
files they use are assets (`assets.md`). Modelled on Unity's GameObjects and
components, kept simple. **Proposed** marks what is suggested; what is
settled is at the end.

## The model (proposed)

- **Scene:** what one file holds: a list of objects. A route's openRTS layer,
  a car, a cab, a station are each a scene.
- **Object** (Unity's GameObject):
  - `id`: a 64-bit number, stable, written in the file (Unity's fileID);
    new objects get a random one, so two people adding objects to copies of
    one scene do not clash;
  - `name`, `active`;
  - `parent`: an object of the same scene or none; children in order;
  - its components, in order. Every object has one `Transform`.
- **Component:** a C++ type with its fields: `Transform` (position,
  rotation, scale under the parent), `Model` (any imported model, a `.s`
  or a glTF: the importers turn both into one representation,
  `assets.md`), `Light`, `MstsLink` (a converted object's tile and UiD),
  later `Collider`, `Signal`, `Track`, `Script` (Luau), a car's parts
  (`visual-parts`). One kind of component per type name.
- **Registry:** type name → how to make it. The editor's "Add component"
  lists it; the loader makes components by it. A plugin or a pack adds its
  own types to it.

```cpp
namespace openrts::scene {
class Object {
public:
    ObjectId id() const;
    std::string name;
    bool active = true;
    Object* parent() const;
    std::span<Object* const> children() const;
    Transform& transform();
    template <typename T> T* get();  // nullptr when it has none
    template <typename T> T& add();
    void remove(Component&);
};
class Scene {
public:
    Object& create(std::string name, Object* parent = nullptr);
    void destroy(Object&);            // with its children
    Object* find(ObjectId);
    std::span<Object* const> roots() const;
};
}
```

Not a runtime ECS: the scene is what the editor edits and what is loaded.
The game builds its own structures from it (the renderer's objects from
`Model` / `Light`, the simulation's cars from a car's components),
as now from `.w` and `.eng`. The simulation keeps its typed components
(`car-architecture.md`: "not a general ECS").

## Fields: one function for everything (proposed)

A component lists its fields once, in `fields()`. The same list is used to
write the file, read it back, draw the inspector, keep undo and compare:
what Unity gets from reflection.

```cpp
struct Light final : scene::Component {
    OPENRTS_COMPONENT(Light, "Light");
    glm::vec3 colour{1.0f};
    float range = 25.0f;
    float half_angle = 30.0f;
    LightKind kind = LightKind::cone;

    void fields(scene::Fields& f) override {
        f.field("colour", colour, {.label = "Colour", .colour = true});
        f.field("range", range, {.label = "Reach", .unit = "m", .min = 0.0f});
        f.field("half_angle", half_angle, {.label = "Half angle", .unit = "°", .min = 0.0f, .max = 90.0f});
        f.choice("kind", kind, {{LightKind::cone, "cone"}, {LightKind::sphere, "sphere"}});
    }
};
```

- `Fields` has a `field` for `bool`, whole numbers, `float`, `double`,
  `std::string`, `glm` vectors and `quat`, `ObjectRef` (an object, by id),
  `AssetPath` (a VFS path); `choice` for an enum by names; `list` for a
  `std::vector` of values or of structs with their own `fields()`.
- Five `Fields`:
  - the writer: the file's text (with a strict JSON mode for MCP,
    `editor.md`);
  - the reader: from the file;
  - the inspector: ImGui controls by type, with the label from `tr()`
    (Russian first) and the unit as text beside it;
  - undo: a component's fields before and after an edit;
  - the binary writer and reader: built scenes, the ones the game reads
    (tags, a string table, enums by name; JSON5 → binary → JSON5 loses
    nothing).
- The metadata (label, unit, range) is only for the inspector; the file
  holds names and values.
- The plan of the mods' API (2026-12-05) grows `fields()` into one
  description of a type (fields, properties, methods, events) that the
  Luau scripts use too, and adds components written in Luau
  (`scripting.md`, "Mods and their API").

## The file

JSON5 (settled), like the materials (`pbr-materials.md`, `core/json5`): comments, a
comma after the last item, diffs that read, an error with its line and
column. `<name>.scene.json5`.

```json5
// openRTS scene
{
  format: "openrts.scene",
  version: 1,
  objects: [
    { id: 4503599627370517, name: "Станция", components: [
        { type: "Transform", position: [1024.5, 12.0, -340.25], rotation: [0, 0, 0, 1], scale: [1, 1, 1] },
    ]},
    { id: 1125899906842701, name: "Фонарь", parent: 4503599627370517, components: [
        { type: "Transform", position: [3, 0, 5], rotation: [0, 0, 0, 1], scale: [1, 1, 1] },
        { type: "Model", file: "ROUTES/Kuban_openrts/SHAPES/lamp.s" },
        { type: "Light", colour: [1, 0.9, 0.7], range: 25, half_angle: 30, kind: "cone" },
    ]},
  ],
}
```

- **Flat:** the objects in one list, the tree by `parent`, in order (Unity
  does the same). A change to one object is one place in a diff, and
  merges stay easy.
- **Every field is written,** defaults too: the file says what it means even
  after a default changes.
- **Ids** are whole numbers below 2^53, so a JSON5 number holds them
  exactly.
- **Position** in double (`glm::dvec3`): a route's scene in the route's
  metres, its tiles included, without losing millimetres. Rotation as a
  quaternion; the inspector shows degrees, as Unity does.
- **Asset references** by VFS path (`vfs.md`), not GUIDs: MSTS content is
  found by path, and a mod's file wins over the route's as everywhere.
- **What it does not know it keeps:** a component of an unknown type (a
  plugin missing, a newer build's) and an unknown field are kept as they
  were read and written back as they were (Unity's "missing script").
  The inspector shows them as text that cannot be edited.
- **Errors:** a bad file does not load, with the line and column; a field
  of a wrong type is a warning with its place, the default kept.
- **Version:** `version` for the whole file. A renamed field or type gets a
  line in an upgrade table when it happens.
- **Source and built:** the JSON5 file is the source, kept in the project
  (`editor.md`, 2.3). Building turns it into a binary scene
  (`<name>.scene.json5.orc`), and that is what the game reads.

## The map editor (the first one; the user, 2026-12-04)

- **In the game:** an edit mode of the game itself, the world already
  loaded; it needs the hot reload of everything it changes (`assets.md`,
  "Hot reload").
- **openRTS maps only.** MSTS, Open Rails and RTS routes are not edited:
  for them only what the inspector does now (`inspector.md`: the lamps and
  their `.openrts` files). Editing over an RTS route (its `.w` objects
  changed by UiD) would be patch upon patch; an RTS route is converted
  into an openRTS one instead (below), and that one is edited.
- **A map is scenes by tile:** one scene for each world tile (2048 m, as
  the `.w` files), `Scenes/tiles/<x>_<z>.scene.json5` in the project, and
  `Scenes/route.scene.json5` for the route itself and what spans tiles;
  building puts them into the route (`editor.md`, 2.3). They are loaded
  around the camera as the `.w` files are now. Positions in a tile's scene
  are in that tile's metres.
- **Tools:** a model dragged from the Assets window onto the ground or the
  track; a gizmo to move, turn and scale (the lamp gizmo's handles,
  `inspector.md`); snapping to the ground and to the track; copy, delete,
  undo.
- **What is edited is what is played:** in the editor the game runs the
  project's scenes live, so a placed object is in the game as it was put,
  at once; a built route holds them in binary.
- Terrain, track and the objects on the track: `editor.md`, stages 3–5.

### The layout: the game in a window of its own (proposed; the user, 2026-12-04)

As in Unity or Unreal: with the editor on, the game is not under the
windows but one of them, in Edit and Play tabs docked among Hierarchy,
Inspector, Log and Assets (`editor.md`, stage 1).
- **Docking:** ImGui's docking branch (`v1.91.9b-docking`, the same
  version, a superset of the present one, so the windows there now keep
  working; the build pins `v1.91.9b` from master now, the switch is stage
  1). A dock space over the whole program's window; every window
  (the editor's and the present ones: Train, World, Performance, the
  inspector) docked, tabbed, floated or closed; the layout kept in the
  user data folder, with a "Reset the layout" for the default one.
- **The game's window:** the scene drawn into a texture the size of that
  window, as captures are drawn now (the window's offscreen frame), and
  shown in it (`ImGui::Image`). Its render targets (depth, HDR, MSAA, the
  inputs of DLSS, TAA, TAAU) follow its size; while a splitter is
  dragged, sized again once it stops.
- **Input:** the game takes the mouse while it is over its window and the
  keys while its window has focus; the other windows take theirs.
  Positions relative to the game's window, through one function used
  everywhere the cursor is read now (some twenty places: clicks in the
  world and in the cab, the camera, the gizmo, picking cars).
- **The game's own interface** (messages, the cab's hints, the HUD
  panels) inside the game's window, not across the whole program's.
- **Play, Pause, Stop** at the top: ▶ starts a session (the trains, the
  clock, the activity) and shows the Play tab, ⏹ drops it and goes back to
  Edit. What is changed stays, unlike Unity's Play mode; the track and the
  objects on it are locked while a session runs. A key shows the game over
  the whole program's window and back.
- **Without the editor** the game draws straight to the screen as now: no
  copy, no cost.
- Later: a Scene view and a Game view at once (the editor's camera with
  its gizmos beside the player's; two renders a frame, the fps paid for
  it); windows taken out onto another monitor (ImGui's multi-viewports:
  its WebGPU backend does not do them yet).
## The RTS → openRTS converter (proposed; the user, 2026-12-04)

A tool that makes an openRTS project (its sources, `editor.md` 2.3) of an
MSTS / RTS route, in a folder of its own; building makes the openRTS route
of it. The original stays as it is. One way only: nothing converts an
openRTS route back into an RTS one, or a built route back into a project.
- **The route:** `.trk` (name, start, environments) → `route.scene.json5`
  and data assets.
- **The objects:** each tile's `.w` → its scene; every object an object
  with `Transform` (its position and quaternion in the tile's metres),
  `MstsLink` (its tile and UiD) and the components of its kind: `Model`
  (the `.s`, its flags), `Light` (its
  shape's lamps, the `.openrts` overrides applied), `Forest`, `Transfer`,
  and the MSTS kinds tied to the TDB as components of their own until
  stages 4–5 replace them: `MstsSignal`, `MstsSpeedPost`,
  `MstsLevelCrossing`, `MstsPickup`, `MstsCarSpawner`, `MstsTrackObj`,
  `MstsDyntrack` (`editor.md`, 2.5). A kind openRTS does not know yet is
  kept as a component of unknown type with the `.w` block's values, so
  nothing is lost.
- **Kept as they are in the first version, as assets:** the terrain (`.t`,
  `_y.raw`, `_f.raw`), the track database (`.tdb`, `.rdb`, `tsection.dat`),
  signals (`sigcfg.dat`, `sigscr.dat`), paths and activities. The
  simulation, signals and paths then work unchanged on a converted route.
  Terrain becomes openRTS's own at stage 3, the track at stage 4, its
  items at stage 5 (`editor.md`); signals keep RTS's logic, and signals of
  openRTS's own come later, as an experiment.
- **Files:** the route's own folders (shapes, textures, terrain textures,
  sounds, environments) copied with it, `GLOBAL` referred to as it is.
  Converting is for the user's own copy: whether a converted route may be
  shared is up to the original's licence.
- **The game runs an openRTS route:** the world from the tiles' scenes
  instead of `.w`, the rest as for an RTS route, all through
  `RouteContent` (`editor.md`, 2.4); the server too.
- **Check:** a converted route looks as the original from the same
  places (captures compared) and its paths are laid the same
  (`openrts_path_check`); a test on an installed route.

## Later (proposed)

- **Prefabs:** a scene used as an object in another one (`prefab:
  "path"`), with overrides by object id and field: a station, a signal with
  its mast, a car's part.
- **Network:** a scene sent as its file; edits by several people at once are
  not planned.

## Steps

The order of work is `editor.md` (2026-12-05): the editor's shell first
(stage 1), then the `scene` module, the representation of openRTS's own,
projects, building and the converter (stage 2), objects and terrain
(stage 3), track (stage 4), the objects on the track (stage 5). Prefabs are
"Later" there.

## Settled (the user, 2026-12-04 and 2026-12-05)

- The format: JSON5.
- The editor: in the game, with a hot reload of everything; the game in a
  docked window of its own, as in Unity or Unreal, in Edit and Play tabs.
- MSTS / Open Rails / RTS routes: not edited, only the inspector's present
  functions; an RTS route is converted into an openRTS one, one way only.
- Every imported format (`.s`, glTF, ACE, PNG…) becomes one representation
  of openRTS's own; a project of sources is built into a route, and
  nothing turns a built route back into a project (`assets.md`,
  `editor.md`).
- Signals keep RTS's logic (`sigcfg.dat`, `sigscr.dat`); signals of
  openRTS's own come later, as an experiment.
- MCP: AI clients edit the map through the editor's own commands
  (`editor.md`).
