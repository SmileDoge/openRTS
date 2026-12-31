# A map's signalling file (`signalling.json5`)

Built 2026-12-31. A map, or a mod over it, may carry a file that says what
openRTS cannot derive of the map's signalling by itself. For now it does one
thing: it names the **zones** where the signals' lights are lit by openRTS's
interlocking and not by the map's scripts. A map without the file works as
before, to the bit.

- Where: `ROUTES/<route>/signalling.json5`. In a mod:
  `MODS_OPENRTS/<mod>/ROUTES/<route>/signalling.json5`, the mod named in
  `openrts.ini`'s `[Mods]`. The map's own files are not touched.
- Who reads it: the server, with the interlocking on the route on
  (`--signalling-route`). Players and consoles need neither the file nor the
  mod: the server sends them the lights.
- Single player does not read it yet (see "Limits").

## The file

```json5
{
    format: "openrts.signalling", version: 1,
    profile: "cis",
    base: { tdb: "sha1:…", world: "sha1:…", sigcfg: "sha1:…" },
    zones: [
        {
            name: "Титаровка — Ведмидивка",
            stations: ["Титаровка", "Ведмидивка"],
            tracks: ["Титаровка — Ведмидивка:I", "Титаровка — Ведмидивка:II"],
        },
    ],
}
```

| Word | What it is |
| --- | --- |
| `format`, `version` | `openrts.signalling`, `1` |
| `profile` | the country's rules; `cis` |
| `base` | the map's files the author had, by SHA-1: `tdb` the track database, `world` the WORLD folder, `sigcfg` `sigcfg.dat`. The server's console prints them: `signalling base` |
| `zones` | the zones: a `name`, whole `stations`, `tracks` of stretches written `<station> — <station>:<track>`. The smallest zone is one station or one track |

All five are needed. `stations`, `signals`, `routes`, `stretches` and
`hidden_doubts` (the author's corrections) are read and checked by their
form and **have no effect yet**; the server's journal says so.

**Read strictly.** Anything wrong (a word missing, twice, of another kind, a
hash that is none) and the file is not taken at all: the journal lists every
fault with its line, and the map lights every signal. A word the server does
not know is passed over and named in the journal.

**On the map.**
- `base` is not the installed map's: the journal says which file is another,
  and the zones are lit all the same, as they are named by stations and
  tracks.
- A zone names a station or a track the map has not: that zone is left to
  the map whole. Cut short it would have other borders than its author
  meant.

## Not to be taken for `packs/signalling`

| | `signalling.json5` | `packs/signalling/<route>.json5` |
| --- | --- | --- |
| Whose | the map's author's, or a mod's | openRTS's own |
| Where | in the map or in a mod | `GLOBAL/OPENRTS/SIGNALLING` in the pack `openrts-signalling.zip` |
| What for | who lights the signals; later the author's corrections | where openRTS's derivation is wrong on a map openRTS does not own: trap switches, names, block kinds |
| Changes the line consoles get | no | yes |

Both may be there at once; neither changes the other.

## Who lights the signals

In a zone the interlocking says the aspect and the server picks for the
mast's heads the draw states that burn exactly those lamps
(`server/src/signalling_lights.cpp`). The scripts of these heads are not run
meanwhile. What another script, the cab signal, the КЛУБ and a train's
computer read from the signal is the RTS aspect and the speed the mast's own
script has with those lamps (`simulation/src/signal_outcomes.cpp` runs the
script with every answer the map may give).

- **Which head.** The one whose way is set as the switches lie; when none
  is, the first that has the light.
- **No such lamps on the mast.** The nearest picture that lets no more past.
  `signalling lights check` lists them.
- **Not touched:** route indicators, letters and digits, by the mast or on a
  mast of their own: their scripts run as before.
- **An aspect picked by hand** (the console's «manual», `signal …`) is
  refused in a zone: the signal opens with its route.

### The borders

- **The map's signal before a zone's** reads our signal as it reads any. A
  closed one says `STOP_AND_PROCEED`, as the scripts have it, so the signal
  before it shows yellow and not red.
- **A zone's signal before the map's** looks at the lamps of the map's
  signal: closed, open at a reduced speed, open. When the interlocking has
  another word for that signal, the stricter counts. A difference that
  stands 2 s goes into the journal, once a case.

### Switching

The form's «Огни в зонах карты», `--signalling-lights openrts|map`, and on a
running server:

| Command | What it does |
| --- | --- |
| `signalling lights` | the zones, who lights them, the signals, the time a step takes |
| `signalling lights map` / `openrts [<zone>]` | all the zones, or one by its number, given over |
| `signalling lights check` | the lights the zones' masts cannot show |
| `signalling base` | the map's hashes, for `base` |

A zone does not go over while a track of it is occupied, a route is set in it
or a stretch is being turned; the answer names what is in the way.

## Limits

- **Single player** runs the map's scripts itself, without a server and
  without the interlocking. A server on the same computer does for a try.
- Exit signals of many maps have no lamps for the invitation beside the red:
  the red alone burns.
- A mast that draws «white» by its red lens burns red, and says «closed» to
  the cab; the map's script says «open» there.

## Checks

- `openrts.signalling_file`: the reading, 25 wrong files, a mod's file over
  the map's, the zones on the training line.
- `openrts.content.signalling_zone` (the installed Kuban, by a file made on
  the spot): the borders both ways, the switching and its refusals, a change
  of direction, burnt lamps, the invitation, every route of two stations,
  traffic through the zone, and the codes and speeds a train gets against the
  scripts' for the same lamps.
- By hand, on any map: `openrts_signalling_zone_test <game folder> masts
  <route>`, `words <route>`, `run <route> <minutes> <seed> <trains> all`.
