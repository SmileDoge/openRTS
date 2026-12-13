# Train displays (RmlUi)

Status (2026-12-13): built. A car's shape names displays in its side file
`<shape>.s.openrts`. A display is a document in RML and RCSS
([RmlUi](https://github.com/mikke89/RmlUi), MIT), drawn into an image of
its own and put on the car in place of one of the shape's images. It can
be a destination board on the body or a screen in the cab. A locomotive
DLL sets the display's variables through openRTS's extension of `ts.h`
(`include/openrts/dllhost/openrts_ts.h`). The plan this follows is
`scripting.md`, "Windows and screens: RmlUi".

## What a display is

- **Over an image.** A display is drawn over every primitive of the shape
  that draws its image (the `.ace` file it names). Where a shape lists
  that image more than once, the display covers all of them. The rest of
  the shape is drawn as before.
- **On the body and in the cab.** It works the same in the car's own
  shape and in its 3-D cab's shape (the cab's `.s` file and its
  `.s.openrts` beside it).
- **One per car.** Each car draws its own copy, so a board can show that
  car's number and a DLL can send each car its own text.
- **A document, not code.** RML and RCSS hold no scripts. A document shows
  data through RmlUi's data bindings (`{{Destination}}`, `data-if`,
  `data-for`). The data are built-in variables, the display's own values
  and what a DLL sets.

## Declaring one

In the shape's side file, `<shape>.s.openrts` (the same file the inspector
and the cargo points use; `inspector.md`, `cargo.md`). A mod in
`MODS_OPENRTS` can bring it, with the shape left untouched:

```text
OpenRTSShapeOverride ( 1
	Display ( "Board"
		Image ( "zdsPass_board.ace" )
		Document ( "displays/board.rml" )
		Size ( 512 128 ) Rate ( 2 ) Samples ( 1 ) Glow ( 1 )
		Font ( "displays/DejaVuSans.ttf" )
		Value ( "Destination" "Київ — Харків" )
	)
)
```

| Entry | Meaning |
|---|---|
| `Display ( "name" ... )` | the display's name; a DLL addresses it by it (case not minded) |
| `Image ( "file.ace" )` | the image it is drawn over, a file name as the shape gives it (case not minded) |
| `Document ( "file.rml" )` | its document, from the shape's folder; a leading `/` is the game's root |
| `Size ( w h )` | its pixels; 512 × 256 without it |
| `Rate ( n )` | redraws a second at most (30 without it) |
| `Samples ( 1 \| 4 )` | its edges' smoothing (4 without it) |
| `Glow ( 0 \| 1 )` | 1: its own light, bright at night as a screen (the default); 0: lit by the scene as the texture was |
| `Font ( "file.ttf" )` | a font the document uses, from the shape's folder; any number of them |
| `Value ( "key" "start" )` | a variable of its own with its start value; a DLL may change it |

A shape may have several displays, each over its own image.

## The document

A document's body binds the data model `model`:

```html
<rml>
<head>
	<link type="text/rcss" href="board.rcss"/>
</head>
<body data-model="model">
	<img src="../zdsPass_board.ace"/>
	<div class="board">{{Destination}} · {{Time}} · {{Speed | format(0)}} км/ч</div>
</body>
</rml>
```

- **Paths** in a document (`href`, `src`) start from the document's folder.
  A leading `/` is the game's root.
- **Images:** `.ace`, `.png`, `.bmp`, `.tga`, `.jpg`. The image the display
  covers can be the document's background, so the board's frame and
  surroundings stay as the author painted them.
- **Fonts:** Windows' Arial, Consolas, Segoe UI and Times New Roman are
  loaded for every document (regular and bold; Arial also italic). Others
  come from `Font ( ... )`. Cyrillic, Ukrainian letters and other scripts
  are drawn as the font has them.
- **Size:** RCSS pixels are the display's pixels. A body of the display's
  size (`width: 512px; height: 128px`) fills the image.

**Built-in variables** (the display's own `Value` of the same name wins):

| Variable | Value |
|---|---|
| `Train` | the train's name |
| `Speed` | its speed, km/h (a number) |
| `Time` | the time of day, `HH:MM` |
| `Hours`, `Minutes`, `Seconds` | the time of day, numbers |
| `Car` | the car's place in the train, from 1 |
| `Cars` | the train's cars |

Numbers are formatted in the document: `{{Speed | format(0)}}` shows
72, `{{Speed | format(1)}}` 72.4.

## Values from a DLL

`include/openrts/dllhost/openrts_ts.h` is a C header with no other
dependencies, for C or C++, x86 or x64. A DLL author may copy it into the
DLL's sources. The DLL finds the functions as it finds RTS's own host
functions: `GetProcAddress` on the program's module. `rts1.exe` has none of
them. A DLL that checks for `NULL` runs in RTS as before and shows its
displays only in openRTS.

```c
#include "openrts_ts.h"

static OpenRTS_TS ext;

void __cdecl Init(Locomotive* loco, ...) {
    OpenRTS_LoadTS(&ext);
}

void __cdecl Run(Locomotive* loco, ...) {
    if (ext.SetDisplayTextW)
        ext.SetDisplayTextW(loco, OPENRTS_DISPLAY_TRAIN, L"Board", L"Destination", L"Київ — Харків");
    if (ext.SetDisplayNumber)
        ext.SetDisplayNumber(loco, OPENRTS_DISPLAY_CAR, "Screen", "Pressure", brake_pipe);
}
```

| Function | Sets |
|---|---|
| `OpenRTS_ExtensionVersion()` | answers the extension's version (`OPENRTS_TS_EXTENSION`, now 1) |
| `OpenRTS_SetDisplayText(loco, scope, display, variable, utf8)` | a text in UTF-8 |
| `OpenRTS_SetDisplayTextW(loco, scope, display, variable, text)` | a text in UTF-16, as RTS's own names are |
| `OpenRTS_SetDisplayNumber(loco, scope, display, variable, value)` | a number |

- **The car:** `loco` is the Locomotive the DLL was given (`Init`, `Run`),
  an auxiliary DLL's or a cab's alike.
- **The scope:** `OPENRTS_DISPLAY_CAR` sets the displays of the DLL's own
  car, its body and its cab. `OPENRTS_DISPLAY_TRAIN` sets them on every car
  of its train (a destination shown on all of them).
- **Names:** the display's as `Display ( "name" )` gives it (case not
  minded), the variable's as the document uses it (case minded). Up to 64
  characters each, a text up to 4096. A car keeps up to 256 values.
- **Kept:** a value stays until it is set again, also before the display
  is first drawn. Setting the same value every step costs nothing more:
  only a change reaches the document.
- **New variables:** a variable the display did not declare (no `Value`)
  works too. The display's data model is made anew with it.
- **The answer:** 1 when taken, 0 when not (an unknown locomotive, a name
  missing).

## Cost and advice

- **Memory:** a display takes width × height × 4 bytes, a third more for
  its mipmaps, and with `Samples ( 4 )` four times width × height × 4 more
  while it draws. A 512 × 128 board is about 0.35 MB; a 1024 × 1024 display
  with smoothing about 21 MB. Each car has its own copy.
- **Give it a small image of its own.** A display replaces its whole image.
  Over a car's 4096 × 4096 livery it costs 85 MB a car and redraws the
  livery's pixels too; at a smaller `Size` the livery under it goes soft.
  A board, a screen, a number plate: each on an image of its own, of the
  size it needs.
- **Rate:** a board whose text changes once a minute needs `Rate ( 1 )`
  or less; a speed readout 5–10. A display is redrawn at its rate while it
  is seen, changed or not.
- **Only what is seen:** a display is drawn while its car is drawn. Its
  copy is freed after about 600 frames unseen and made again when the car
  comes back into view.
- **Glow:** a screen or a lit board keeps `Glow ( 1 )`. A painted plate,
  number or poster takes `Glow ( 0 )`, so it is lit and shaded as the car.

## In a network game

The built-in variables and the displays' own `Value` start values are the
same on every computer. A DLL's values are shown on the computer where
that DLL runs (the train's host). The others see the start values until
the DLL values travel with the train's state (protocol v2, step 3;
`net-protocol-v2.md`).

## Journal

The game's journal (`openrts.log`) says, in the game's language:
- `displays: '<name>' of car <n> on image <i> of '<shape>', <w>x<h>` for
  each display made (the first 20);
- RmlUi's own warnings and errors (`displays: ...`, the first 40): a
  document or a font not loaded, an RCSS error, an unknown variable;
- `displays: RmlUi did not start` or `displays: their drawing on the GPU
  did not start` when displays cannot be drawn at all (no WebGPU).

## As built

- `formats/src/shape_override.cpp`: `Display ( ... )` read and written
  (`tests/shape_text_test.cpp`).
- `viewer/src/rml_render.cpp`: RmlUi's render interface on WebGPU, into
  RGBA8 images with premultiplied alpha, optional 4× smoothing and
  mipmaps.
- `viewer/src/train_displays.cpp`: the displays' copies by car, their data
  models, files from the game's file system, fonts, redraws by rate.
- `viewer/src/train_view.cpp`: the displays put over the body's and the
  cab's images; DLL values by car.
- `dllhost/src/exports.cpp`, `host.cpp`: the four functions, the values
  kept by car and sent every step (`CarOutput::display_variables`, DLL
  host protocol 26; `tests/dllhost_test.cpp`).

## Not yet

- Clicks on a cab's screen (a touch screen as buttons): `scripting.md`.
- Luau mods setting displays (`doc.Model`): `scripting.md`.
- Displays on the world's objects (a station's departure board).
- DLL values over the network (above).
