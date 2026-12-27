# Mod: the downloadable planes in the campaign (issue #27)

**This is a mod, not a part of the original downloadable content.** The four planes once offered on Xbox Live (**Fury**, **Firebrand**,
**Hellhound**, **Vampire**) could only be flown in multiplayer. The mod puts them in the single player campaign: they stand in the
hangar from the start, and each can be upgraded with money and tokens like the game's own planes.

- **Official:** the base planes' stats, handling, weapons, models and paint, from the player's **own copy** of the downloads
  ([dlc-import.md](dlc-import.md)). The port has none of their data.
- **The mod's own:** the place in the campaign, the upgrades with their stats and prices, and the added mission rules.

Off by default, Windows only.

Written with AI assistance (Claude), from the files themselves and the game's own code. The rules were first worked out as a separate
mod of the same author, which was played.

## Using it
- Launcher: **Downloadable content**, **Import** once, then **Planes in the campaign (mod)**. **Planes, maps and modes** may be on or off.
- RecompLauncher: tick **Mod: downloadable planes in the campaign** at setup and pick the `.zip`.
- Command line: `CrimsonSkies.exe --prepare --campaign-planes` makes the files without a window (`progress <0-1> <text>` lines;
  exit 0 on success, and `campaign_planes` is switched on). If no plane was imported yet, it imports first, as `--import-dlc` does.
  Without `--prepare`, `--campaign-planes` and `--no-campaign-planes` switch it for one run.
- A set with some of the planes works too. A damaged pack is left out and named.
- Works with the USA disc and the Australian Xbox Store version. With any other data the option stays off and says why.

## What is official and what is the mod's
Checked by script, every value of the three tables a download has (plane, gun, projectile) against the files the mod makes: the four **base planes
have the official values**, those the mod adds or changes are

- the names of their entries, weapon and model, so that a download that is loaded too cannot clash with them;
- the price of the upgrade, which the downloads do not have, as they were made for multiplayer;
- how far below the plane a picked-up package hangs (1.0 to 1.3), which they do not have either.

The **upgraded planes** are the mod's:

| Upgrade | Fury | Firebrand | Hellhound | Vampire |
|---|---|---|---|---|
| Top speed | +50 | +50 | +50 | +50 |
| Boost speed | +30 | +30 | +30 | +30 |
| Health | +1200 | +1200 | +1200 | +1200 |
| Ammunition, in all | 140 | 20 | 84 | 20 |
| Shots a second | as the game's upgraded machine cannon | 0.87 | 12 | 1.13 |
| Damage a shot | as the game's upgraded machine cannon, a little less than before | unchanged | unchanged | unchanged |
| Money and tokens, as the upgrade of the | Devastator | Brigand | Desert Fox | Piranha |

Every plane of the game gains the same speed and health with its upgrade. An upgraded plane wears the download's Fortune Hunters paint.
The name signs and the pictures on the upgrade screen are drawn on the player's PC from the plane's model and from letters of the
game's own signs. The surface map that gives the campaign's planes their shine is made from the plane's paint.

**Mission rules.** Three missions ask which plane the player flies and know only the game's own. The two parts of Gauntlet get a rule for each added plane, a copy of the
Bandito's without the landing and two short films that show that plane. The sea cave gets them in its list of planes. Nothing changes there for the game's own planes.

**The enemy's Fury.** The Fury uses the entries `AI_Fury_Cajun` and `AI_Fury_Navajo`, an enemy's, which no mission names.

**Landing and taking off.** The downloads have no scenes for this, as nobody lands in multiplayer. At the Pandora's dock and guns, at service stations and on
landing strips an added plane plays those of the game's own plane nearest in size: the Fury the Gangster's, the Firebrand the Piranha's, the Hellhound the CopPlane's, the
Vampire the Desert Fox's. They move the plane as a whole and the camera, not its flaps, rudders and propeller. On a strip the Hellhound plays the Piranha's, as the camera of the CopPlane's ends
under its belly. **The added planes have no wheels**, so on a strip they stop a little above the ground. Their pilot is a part of the hull and stays in his seat: Nathan, who climbs out of
the lending plane or into it, is left out of the scene. The scenes for landing on the cargo ship, which only three of the game's planes have, are not lent.

## Saves
The save holds, for each of the four, whether it is locked, owned or upgraded, the money and tokens, and the name of the selected plane.

| What the player does | What happens | How we know |
|---|---|---|
| Turns the option on with an older save | The four planes are in the hangar, not upgraded | played with the earlier mod |
| Turns it off with one of them selected | The Devastator is flown. The save keeps the planes and upgrades | run, with a copy of a save |
| Turns it on again | The planes are there again, upgraded where they were. Once another plane was picked in the hangar, that one is the selected one | run, with a copy of a save |
| Has a plane selected whose download is missing or damaged | The other planes are there. The save keeps the missing one, and the Devastator is flown | the start and the save: run, with a copy of a save; the plane flown: from the code, the same check as with the option off |
| Upgrades a plane | Money, tokens and the save agree | run, with a copy of a save |
| Changes the option in the middle of a mission | The state of that mission (`checkpoint.dat`, no save) is deleted, and the mission starts again | **not tested**, from the code |
| Turns it off after an added plane was used in Gauntlet or the sea cave | The missions see the Devastator | **not tested**, from the code |
| Imports a save that has the planes (**Import a save**) | The copy is the same text, the planes and the selected one included, signed for this game. The import does not look at the option; with it off, the rows above hold | the copy: checked on files. **Not tested** in the game |
| Opens the save in a version without this mod | The game reads the values it does not know and writes them back. With the Firebrand, the Hellhound, the Vampire or an upgraded one of them selected, a Devastator is flown, but Gauntlet asks for the plane by its name and would not go on; with the Fury, the enemy's Fury is flown. Picking a plane in the hangar puts that right | **not tested** with a save; two of these tried by setting the selected plane in version 1.27.0, the rest from the code |
| Goes back to a version without this mod while the option is on | The game may use the mod's files again from its cache in `hdd\Z`, and the hangar would have more planes than the program expects | **not tested**, from the code. Turn the option off and start the game once first, or empty `hdd\Z` |

## With the option off
What is still different from a version without the mod:

- **The game's code** has 18 more calls (21 with the title update merged in, which has some of the functions twice), at the places that hold the number
  of stands and where the scenes of landing and taking off start. Each returns at once. As the list of these places is an input of the translation, the game's code is prepared once more after
  the update to this version, and not again when the option is switched.
- **Two hooks of the cheats**, which every read and write of a game variable passes, look at the name of the selected plane first. Only one of the four
  planes there changes the answer, to the Devastator. A save has one only after the option was used.
- **The launcher** has one more row, and reads the imported planes' archives when it opens, to name a damaged one. `settings.toml` has one more line.
- **`--import-dlc` with nothing to import** says that no download was found.
- **Files:** none are made, and the disc's are read. After the option was on, these stay until deleted by hand: `mods\campaign-planes` (120 MB),
  `mods\campaign-planes-update`, and the planes' paint in `textures\ai`. The game has no use for them then.

`default.xbe`, the disc image and an extracted game are never written to, on or off.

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
   of the update's archive with the four planes in it is made in `mods\campaign-planes-update\` and used in its place. It is made again
   when it is damaged or the update or the packs are others (SHA-1s, checked at each start); `mods\campaign-planes\update.txt` has them.
5. A scene is asked for by a name made of the plane's model and the place. `campaign_scenes.cpp` puts the lending plane's name in there; no
   scene is copied or changed. The game passes over one that a level does not have, as it does without the mod. A scene is over when its
   camera has come to its end. At service stations and strips the scenes also move the lending plane's own parts, to where that plane has them:
   those tracks are left out for an added plane, and on a strip Nathan's too. Should a camera not come to its end, the scene is ended two seconds after its length, so that a mission cannot wait for it.
6. Finer paint: the downloads' skins are 256 x 256, the game's own campaign planes have 512 x 512. `campaign_paint.cpp` makes them 1024 x 1024
   and draws the small hand of cards anew from the Devastator's. They are drawn as a texture pack is, below the player's own pack
   (`textures\replacement`) and the AI one. **AI textures** makes better ones with Real-ESRGAN, in `textures\ai\`.

| File in `src/common` | What it does |
|---|---|
| `campaign_planes.cpp` | the option: files, cache, switching, messages |
| `campaign_hooks.cpp` | the game's code: stands, and a selected plane that is not there |
| `campaign_scenes.cpp` | the game's code: scenes of landing and taking off |
| `campaign_build.cpp` | what goes into the three files |
| `campaign_tables.cpp`, `campaign_files.cpp` | the game's tables, bundles, models and zips |
| `campaign_pictures.cpp`, `campaign_paint.cpp` | signs, upgrade pictures, surface maps; finer paint |

## Tests
- `tools\test_campaign_planes.ps1` builds `work\test_campaign_planes.exe <game folder> <folder with the four zips> <output folder>`, which runs the
  build without the game. From the USA disc (image and extracted) and the Australian Store version it gives the same three files; `data.zip`
  is byte for byte that of the earlier mod, whose own script finds every part, picture and value of the downloads in them.
- The setup step and the game's own start, by hand: no DLC, a missing pack, one with a changed byte, one cut short, a changed `data.zip`, a build
  ended halfway, one of the made files deleted or cut short. The game starts each time, with the planes that are whole or without any.
- The values of the base planes and of the upgrades above: read from the made files and compared with the three tables in each download.
- With the option off, the translated game differs from one without the mod only by the hooks, which return at once ([With the option off](#with-the-option-off)).
- In the game, with the port's version 1.27.1, on Windows 11 with a GeForce RTX 5090, seen in screenshots of unattended runs with scripted button presses:
  - the hangar of a new campaign, all four planes at the front: USA disc's files, with and without the title update, and the Store version;
  - a mission in each of the four, guns and special weapon fired; the Fury flown into the ground until "Mission failed";
  - the four upgrades bought in one visit; the money, the tokens and the save agree;
  - the option off with one of the planes selected, then on again: the planes and upgrades were still there. That run was from the disc image.
- In the game with version 1.28.0, on the same PC and in the same way, the USA version, started straight into a mission:
  - loading with everything on, title update too: first sound after 0.87 s and first 3D scene after 0.93 s (median of 8 starts, one restart each);
  - the cheats for health, ammunition and boost with the Fury: the ammunition stayed full; the other two had no effect to see in that run;
  - a 21:9 window with a wider view (Vampire), 120 fps (Firebrand; the rate itself was not measured), 3D side by side (Hellhound);
  - both options off: the Devastator is flown and no files are made;
  - a copy of a real save opened with the option on, then off: planes, upgrades, money and tokens stayed;
  - landing and taking off at the Pandora's dock: all four, the Fury and the Firebrand with the title update off, the Hellhound and the Vampire with it on;
    at one of its guns: the Vampire, title update on. The scenes play and the game goes on by itself;
  - the same on a landing strip: all four, title update off, and the Hellhound with it on; at a service station: the Hellhound, title update on, and the
    Vampire, title update off, 200 dollars paid and the ammunition filled up.
- The scenes of landing and taking off, without the game: all that are borrowed are in each of the 20 levels of both editions, with a camera that
  ends with the scene; the translated code has the calls at the right instructions, for the USA disc, the Store version and with the title update;
  the calls themselves, with made-up memory.
- With the Store version and version 1.28.0, title update on: the hangar, and a mission in the Vampire with its special weapon fired.
- RecompLauncher 0.95.0-beta.2 with a local build: the option is off by default, the tick at setup makes the files and switches it on, alone or together
  with the downloadable content's, and the game's settings page switches it off.
- With the earlier mod, whose tables these are, a player flew all four planes, bought the upgrades, fired and crashed.
- Not tested: a whole campaign from start to end, a mission with the Store version in the Firebrand or the Hellhound, the scenes of landing and taking off with the
  Store version, or with the Fury and the Firebrand at a service station, VR with these planes, the other languages, other graphics cards, starting the game from
  RecompLauncher, and a Linux build (the hooks are meant to compile there and do nothing).
