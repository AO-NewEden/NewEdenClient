# NewEdenClient

An open source, cross-platform Anarchy Online client, written in C++ with the
[Godot](https://godotengine.org) engine.

The project is at its very beginning. It draws the ground, water and placed objects of outdoor
playfields, and has no game features yet.

## Requirements

- Godot 4.7 or newer
- CMake 3.25 or newer, and Ninja
- A C++20 compiler
- Python 3, which Godot's C++ bindings use while building
- MinGW-w64, only for building the Windows version on Linux
- Catch2 version 3, only for the tests
- OpenColorIO 2.4, only for writing the colour files again

## Build

Get the source with Godot's C++ bindings:

```sh
git clone --recurse-submodules https://github.com/AO-NewEden/NewEdenClient.git
```

Then, in the `NewEdenClient` folder, choose a preset and a build folder outside the source:

```sh
cmake --preset linux-debug -B ../build/linux-debug
cmake --build ../build/linux-debug --target neweden
```

| Preset | Use |
| --- | --- |
| `linux-debug` | The Godot editor on Linux |
| `linux-release` | Exported games for Linux |
| `windows-debug` | The Godot editor on Windows |
| `windows-release` | Exported games for Windows |

The finished library goes into `game/bin/`, where Godot looks for it.

Colour goes through [OpenColorIO](https://opencolorio.org): the scene is lit in ACEScg, and shown
through the ACES 1.0 SDR view of OpenColorIO's built-in configuration
`cg-config-v2.2.0_aces-v1.3_ocio-v2.4`. Neither players nor builds need OpenColorIO, as the files
made from it are in the source. After changing the configuration in `tools/colour/main.cpp`, build
the `colour` target to write them again.

## Run

Import the project once, then start it with the folder of your Anarchy Online installation, the one
that contains `cd_image`:

```sh
godot --headless --path game --import
godot --path game -- --game=<game folder> --playfield=565
```

This draws Newland Desert. Try 540 for Old Athen or 4582 for ICC Shuttleport; `rdbinfo --playfields`
lists the others, and says which have an open sea.

The camera starts above the middle. `--view=<x>,<height>,<z>,<turn>,<tilt>` starts it somewhere else, in
the game's coordinates and degrees. This stands at the water's edge of ICC Shuttleport's beach:

```sh
godot --path game -- --game=<game folder> --playfield=4582 --view=985,24,765,80,-10
```

A day on Rubi-Ka lasts six hours, and the sky follows your computer's clock: the large sun rises at
midnight, 6:00, 12:00 and 18:00, and sets three hours later. `--time=4:30` starts at another time, and
`--time=2026-12-31T4:30` on another day, as the moons are elsewhere then. `--time-speed=60` shows an
hour in a minute, and `--time-speed=0` stops the sky.

Deserts have thin clouds now and then, and sand storms, which everyone in the world has at the same
moment. `--storm=1` and `--cirrus=1` show them at once, and 0 keeps them away. There are two kinds of
clouds: `--cirrus-kind=bands` and `--cirrus-kind=feathers`.

In Avalon (505), Mort (560), Perpetual Wastelands (570) and Three Craters West and East (6101, 6102),
one night in ten has an aurora in the north. `--aurora=ribbons` shows one every night; the others are
`curtains`, `fan`, `violet` and `crimson`, and `cycle` shows one after the other.

`--snow=1` turns on the white Christmas: snow lies on the ground of every outdoor playfield except
those listed in `game/white_christmas.txt` (Inferno and Adonis). It lies right up to the edge of
water, but never within 10 m of lava or acid, nor where the sea's waves run up the beach. On the
objects it lies up to half a metre deep, rounding over the edges of roofs and ledges, on surfaces
less steep than 45 degrees with nothing over them; smaller surfaces catch less. On trees it
settles in clumps along the tops of the leaves, most on the outside of the canopy. Lakes and
rivers freeze over, cracked, with snow drifting in from their shores; falls keep running. Snow
falls in spells, the same for everyone at the same moment; `--snowfall=1` makes it fall as hard as
it can at once, and 0 keeps it from falling. Where snow lies, no sand storms blow.

Lakes, rivers and waterfalls are simulated water, and need the Forward+ or Mobile renderer. A lake
drifts towards the river that leaves it, and what comes down a fall runs on in the river below. Each
waterfall carries what its river brings, in up to 4000 particles; `--fall-water=` sets another
number. Where the water falls well clear of the rock it turns white and breaks apart on its way down;
where it runs down the rock it looks as the river does.

| Control | Action |
| --- | --- |
| W, A, S, D | Fly |
| E, Q | Up, down |
| Shift | Faster |
| Right mouse button, held | Look around |
| F3 | Hide or show the frame rate and the GPU's time for each frame, at the top right |
| F12 | Save a screenshot in `NewEdenClient` in your pictures folder |

A screenshot's file also holds the playfield, coordinates, elevation and direction, and the options
to start at the same spot. `magick identify -verbose <file>` shows them.

## Test

```sh
cmake --preset linux-debug -B ../build/linux-debug -DNEWEDEN_TESTS=ON
cmake --build ../build/linux-debug --target neweden-data-tests
ctest --test-dir ../build/linux-debug --output-on-failure
```

The tests make their own small files and don't need the game.

## Game files

This repository contains no Anarchy Online files, and none may be added to it.

The client reads them from your own installation and never changes them. The first visit to a playfield
takes longer, because its textures are converted for the graphics card. They are kept in
`~/.cache/NewEdenClient` on Linux and `%LOCALAPPDATA%\NewEdenClient` on Windows. That folder can be
deleted at any time.

Where the original puts an object in the wrong place, `game/changes/<playfield>.txt` takes it away. Each
line names a model and its position; no code needs to change:

```
# The basic shop has the advanced one's sign too.
remove 297725 at 291.2 37.3 327.5
```

`game/model_changes.txt` changes how parts of models are drawn, wherever they stand. A part listed as
`separate` gets a mesh of its own, so that its see-through pixels are sorted apart from the rest of its
model; `one-sided` also draws it from the front of its triangles only. `glow texture <texture>` makes
a texture light up at night with the lamps, wherever it is used:

```
# The Bronto Burger sign's neon logo hangs in front of its boards.
separate 38213 part 7
```

## Edit a playfield

An outdoor playfield can be imported as a Godot scene, with its ground, its water, and every placed
object as a node with the original's name. Open the project in the editor:

```sh
godot --path game --editor
```

Then choose Project > Tools > Import Playfields..., and give it the game's folder and the number of a
playfield, such as 670. Once it's finished, open `playfields/670.tscn` in the list of files. The
dialog can be closed while it imports, but the import stops when you close the editor. The same
without the editor:

```sh
godot --headless --path game res://import.tscn -- --game=<game folder> --playfield=670
```

With the dialog's "All outdoor playfields", or without `--playfield`, it imports all of them, which
takes about 15 minutes and 3.5 GB. One that can't be imported is reported, and the others are imported
all the same.

What comes from the game goes into `game/imported`, which isn't part of this repository and is
replaced when you import again. Your changes are saved in `game/playfields/<playfield>.tscn`. The
importer makes that file if it's missing, and never changes it afterwards. To move the view to an
object, select it in the scene's tree and press F over the view.

The water is under `Water`, at the top of the scene's tree. The importer works out a first version of
it from the original's data, but not the sea. You can add more with Add Child Node:

- **Lake**: draw its outline with the path tools above the view, roughly on the land around it. The
  height of the node is the level of the water, which lies wherever the ground inside is lower.
- **River**: draw its path in the direction it runs. The red handles set its width at each point. An
  end that you move close to a lake, another river or a waterfall joins it.
- **Waterfall**: put it on the edge, at the level of the water. The red handles set its width and
  where it lands.

A warning sign in the tree means that something doesn't fit, such as a river that ends nowhere or
runs uphill. Point at the sign to read it.

A river's or waterfall's Flow is in cubic metres a second. Water only runs where the ground is lower
than its level, so a river that you move needs a bed there, or a higher level.

The client shows an imported playfield from its scene, and doesn't need `--game` for it. Start it again
to see your changes. You can move, hide, delete or copy objects, change their materials, and add nodes
of your own. The lamps that light up at night are the lights in the group `night_lights`.

Import a playfield again after updating the client. If the client finds an import that is missing or
too old, it says so, and shows the scenery from the game's files if you give it `--game`.

## Import for players

A client that was exported from Godot imports too, from the player's own installation and without the
editor. `<client>` is its program:

```sh
<client> --headless -- --import --game=<game folder> --playfield=670
<client> -- --playfield=670
```

Without `--playfield`, the first line imports all outdoor playfields, which takes about 11 minutes and
7 GB. Each becomes a package of its own, `playfields/<playfield>.pck`, in `~/.local/share/NewEdenClient`
on Linux and `%APPDATA%\NewEdenClient` on Windows. A package can be deleted, or replaced by importing
that playfield again. The scenes in `game/playfields` are part of the client, so players get everything
that was corrected in them.

To export the client, build the release preset for its system, and install Godot's export templates
from Editor > Manage Export Templates. `game/export_presets.cfg` has a preset for `Linux` and one for
`Windows`. The folder has to exist already:

```sh
godot --headless --path game --export-release Linux <folder>/NewEdenClient
godot --headless --path game --export-release Windows <folder>/NewEdenClient.exe
```

The presets leave out `game/imported`, as nothing that comes from the game may be passed on.

## Convert textures

`neweden-textures` converts all of the game's ground and object textures at once, for the installer.
The result takes about 1.5 GB. It can be stopped with Ctrl+C, and carries on when started again. Later
runs only convert what is new, changed or damaged:

```sh
cmake --preset linux-release -B ../build/linux-release
cmake --build ../build/linux-release --target neweden-textures
../build/linux-release/tools/textures/neweden-textures <game folder> <target folder>
```

The client uses a folder `textures` next to its program, or the one given with
`--textures=<target folder>`. Textures that are missing there are converted when they are needed.

`rdbinfo` lists what an
installation's database contains. `--verify` also reads every record and model, and `--playfields` lists the
outdoor playfields with their size, liquids and placed objects:

```sh
cmake --build ../build/linux-debug --target rdbinfo
../build/linux-debug/tools/rdbinfo/rdbinfo <game folder>/cd_image/data/db --verify
```

## Licence

Copyright (c) 2026 Joseph Crowell.

NewEdenClient is free software under the [GNU General Public License](LICENSE), version 3 only. If you
share a changed version, you must share its source code too. It comes without any warranty.

The libraries in `third_party` keep their own licences: MIT for `bc7enc_rdo`, `godot-cpp` and
`stb`, and the zlib licence for `zlib`. Work this project builds on is credited in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

NewEdenClient is an independent community project. It is not affiliated with or endorsed by Funcom
Oslo AS. Anarchy Online is a trademark of its owner.
