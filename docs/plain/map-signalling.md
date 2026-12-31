# Your map's signalling

If you make a map, openRTS can build its signalling by itself: find the
stations, the routes and the blocks, ask what the map does not tell, and show
which lights will burn. It is all in [the map editor](editor.md), in the
**"Signalling"** window.

This is the signalling the station dispatchers' consoles work by on a server,
and, in the zones the map's author picks, the signals themselves.

## What the map needs

- Tracks and signals. Nothing else has to be drawn.
- A number for every station track: a siding named "Beryozovo п.1" (`п.` is
  "track" in Russian). The station's name is taken from there too.
- Letters for the signals: Н, Ч, Н1, М3. Where there is none, the editor
  proposes a free one.

## Build it

1. Open the map's project in the editor.
2. Menu **"Route" → "Build the signalling"**. On a big map it takes less
   than a second.
3. The "Signalling" window opens below: stations and stretches on the left,
   questions on the right.

After that nothing has to be built by hand: lay a track anew or move a
signal, and the window counts again by itself.

## Answer the questions

A question is a row: what is not clear, where, and buttons with answers. The
first answer is the one the editor proposes. Click the row, and the camera
flies there.

| Question | What to do |
|---|---|
| A signal with no letter | "Name it Н3", or a letter of your own in the Inspector |
| What is it for? | choose: entry, exit, route, shunting, block |
| No route leads from it | look whether it faces the right way and stands on the right track; or "not in the signalling" |
| A track with no number | take the number proposed |
| The station ends with no entry signal | place one |
| How are the trains kept apart? | automatic block or semi-automatic; four aspects and "by the cab signal alone" are in the Inspector |
| Do trains run one way on each track? | one way, or both |

A question does not matter to you: press "Does not matter". "Ask again"
brings such questions back.

Not every question needs an answer: without one openRTS takes the likeliest.

## Put a signal right

Choose the signal. In the Inspector, under "In the signalling", are its
purpose, the stretch's block and how trains run on its tracks. Beside each
value is where it comes from: "found by the map", "by default" or "set by
hand". One button takes the found value back; Ctrl+Z undoes.

Your edits stay when the map changes. When an edit and the map no longer
agree, the editor asks which is right.

## Check the lights

1. Choose the station on the left and press **"Check the lights"**.
2. Click a signal, then the track its train goes to, on the map or on the
   diagram.
3. The route turns green, and the signals on the map light their real lamps.
4. "Free ahead: 0 1 2 3" is how many blocks are free past the route. Change
   it and watch the lights change.

Above the diagram it says what the signal shows and why. When the signal's
model has no such lamps, it says that too. Esc leaves.

## Where it is kept

The letters and the tracks' numbers are in the map itself. The rest is in the
file `signalling.json5` beside it and travels with the map. Without the file
the map works as before.

## What there is not yet

- Route tables, flank switches, speeds and sections by hand.
- A "sit at the console" button in the editor: build the map and run the
  console's simulator.
- In single player the signals work by the map's scripts; lights by openRTS's
  signalling are on a server only.

## More

- [A map's signalling file](../signalling-file.md): what is in it, and how to
  give the lights to the interlocking.
- [The map editor](../editor.md), "Signalling: the author's level".
- [Signals and the АРМ](signals.md).
