# The downloadable planes in the campaign (issue #27)

The four planes once offered on Xbox Live (**Fury**, **Firebrand**, **Hellhound**, **Vampire**) could only be flown in
multiplayer. This option puts them in the single player campaign: they stand in the hangar from the start, and each can be
upgraded with money and tokens like the game's own planes. It needs the player's **own copy** of the downloads
([dlc-import.md](dlc-import.md)); the port has none of their data. Off by default, Windows only.

Written with AI assistance (Claude), from the files themselves and the game's own code. The rules were first worked out as a separate
mod of the same author, which was played.

## Using it
- Launcher: **Downloadable content**, **Import** once, then **Planes in the campaign**. **Planes, maps and modes** may be on or off.
- RecompLauncher: tick **Downloadable planes in the campaign** at setup and pick the `.zip`.
- Command line: `CrimsonSkies.exe --prepare --campaign-planes` makes the files without a window (`progress <0-1> <text>` lines;
  exit 0 on success, and `campaign_planes` is switched on). If no plane was imported yet, it imports first, as `--import-dlc` does.
  Without `--prepare`, `--campaign-planes` and `--no-campaign-planes` switch it for one run.
- A set with some of the planes works too. A damaged pack is left out and named.
- Works with the USA disc and the Australian Xbox Store version. With any other data the option stays off and says why.

**Turning it off** is safe. The game then reads the disc's own files again. If the save has one of the four planes selected, a Devastator
is flown. The save keeps which of the planes are owned and upgraded, and they are back when the option is on again. A change
clears the game's cache in `hdd\Z`, and with it the state of a mission left in the middle, so that mission starts again.

## What is the download's and what is ours
Model, handling, weapon and standard paint are the download's; the upgraded plane wears its Fortune Hunters paint. The downloads
have no upgrade, as they were made for multiplayer, so these parts are the port's choice:

| | Fury | Firebrand | Hellhound | Vampire |
|---|---|---|---|---|
| Upgrade: top speed, boost speed, health | +50, +30, +1200 | the same | the same | the same |
| Upgrade: ammunition | 140 | 20 | 84 | 20 |
| Costs as much as the upgrade of the | Devastator | Brigand | Desert Fox | Piranha |

Every plane of the game gains the same speed and health with its upgrade. The name signs and the pictures on the upgrade screen are
drawn on the player's PC from the plane's model and from letters of the game's own signs. The surface map that gives the campaign's planes
their shine is made from the plane's paint.

## How it works
1. `campaign_planes.cpp` makes three of the game's files again, with the planes in them: `PandoraBridge.bin`, `airplanes.zip` and `data.zip`,
   in `mods\campaign-planes\` (120 MB, about 5 seconds, once). `done.txt` there names the packs they were made from. The inputs must have
   the known SHA-1s.
2. While the option is on, the runtime reads those three in place of the disc's (`kernel::OverlayFile`, for a disc image and
   an extracted game alike). The disc image or folder is never written to.
3. The hangar's carousel is written for ten planes. Ten instructions and two constants hold that number. `campaign_hooks.cpp` hooks them,
   in the disc's program and in the one with the title update merged in, for up to 14. `default.xbe` is not changed, so
   switching the option does not translate the game again.
4. The title update brings its own `game.db`, with a new campaign's starting values, which wins over the disc's. With the DLC on as well, a copy
   of the update's archive with the four planes in it is made in `mods\campaign-planes-update\` and used in its place.
5. Finer paint: the downloads' skins are 256 x 256, the game's own campaign planes have 512 x 512. `campaign_paint.cpp` makes them 1024 x 1024
   and draws the small hand of cards anew from the Devastator's. They are drawn as a texture pack is, below the player's own pack
   (`textures\replacement`) and the AI one. **AI textures** makes better ones with Real-ESRGAN, in `textures\ai\`.

| File in `src/common` | What it does |
|---|---|
| `campaign_planes.cpp` | the option: files, cache, switching, messages |
| `campaign_hooks.cpp` | the game's code: stands, and a selected plane that is not there |
| `campaign_build.cpp` | what goes into the three files |
| `campaign_tables.cpp`, `campaign_files.cpp` | the game's tables, bundles, models and zips |
| `campaign_pictures.cpp`, `campaign_paint.cpp` | signs, upgrade pictures, surface maps; finer paint |

## Tests
- `tools\test_campaign_planes.ps1` builds `work\test_campaign_planes.exe <game folder> <folder with the four zips> <output folder>`, which runs the
  build without the game. From the USA disc (image and extracted) and the Australian Store version it gives the same three files; `data.zip`
  is byte for byte that of the earlier mod, whose own script finds every part, picture and value of the downloads in them.
- The setup step and the game's own start, by hand: no DLC, a missing pack, one with a changed byte, one cut short, a changed `data.zip`, a build
  ended halfway, one of the made files deleted or cut short. The game starts each time, with the planes that are whole or without any.
- With the option off, the translated game differs from one without this feature only by the ten hooks, which return at once.
- In the game, on Windows 11 with a GeForce RTX 5090, seen in screenshots of unattended runs with scripted button presses:
  - the hangar of a new campaign, all four planes at the front: USA disc's files, with and without the title update, and the Store version;
  - a mission in each of the four, guns and special weapon fired; the Fury flown into the ground until "Mission failed";
  - the four upgrades bought in one visit; the money, the tokens and the save agree;
  - the option off with one of the planes selected, then on again: the planes and upgrades were still there. That run was from the disc image.
- With the earlier mod, whose tables these are, a player flew all four planes, bought the upgrades, fired and crashed.
- Not tested: a whole campaign from start to end, a mission with the Store version in anything but the Fury, the other languages, other graphics
  cards, and a Linux build (the hooks are meant to compile there and do nothing).
