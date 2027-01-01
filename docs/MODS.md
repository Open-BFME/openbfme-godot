# Mods

OpenBFME loads RotWK 2.01 mods the way the game itself does: with the `-mod` switch. A mod that runs in retail RotWK 2.01 should run here
unmodified (PLAN rule 6). This page describes what works today (lane MODS-1) and what the modding SDK will add.

## Starting a mod

Pass the mod's folder or archive when you start OpenBFME:

```
openbfme -- -mod "<mod folder>"          (retail's spelling)
openbfme -- --mod=<mod archive>.big
OPENBFME_MOD=<mod folder> openbfme
```

- A **folder** is a mod folder. Every `.big` directly inside it is mounted, and so is every loose file below it.
- A **file** is one mod archive.
- A **relative path** is looked up in the RotWK user data folder ("My The Lord of the Rings, The Rise of the Witch-king Files"), exactly
  as retail does.
- `-mod` can be given twice: once with a folder and once with an archive. If you give two of the same kind, the last one counts, as in
  retail.
- If the path does not exist or an archive in it is damaged, OpenBFME refuses to start the mod and says why. Retail would silently start
  without it.
- Keep the mod **outside the game folders**. The game folders are checked against the clean 2.01 files, and an unknown `.big` there is
  refused. A mod folder must not contain symbolic links.

## Mods installed into the game folder (Edain)

Many mods are not `-mod` folders. Their installer, or the All In One BFME Launcher, puts their archives straight into the RotWK game
folder, and the game loads them with its own files. Edain, Edain Unchained and Ennorath work this way. Retail RotWK then simply
reads the merged folder.

OpenBFME keeps your game folder clean (it is checked against the 2.01 files) and keeps such a mod in its own folder. Point it at that
folder with:

```
openbfme -- --mod-install=<mod folder>
OPENBFME_MOD_INSTALL=<mod folder> openbfme
```

The files in that folder sit where they would sit in the game folder. For example, `<mod folder>\lang\English.big` replaces the game's
`lang\English.big`. The whole set then loads in RotWK's own order:
1. `lang\English*.big`, where the last one wins;
2. the folder's `.big` files, in case-insensitive name order, where the first one wins (so `__edain_data.big` beats `_patch201ini.big`);
3. `apt\*.big`.

A `-mod` can be added on top.

## Which file wins

The order is retail's (RotWK 2.01, Common/ModMount.h). The first source that has a file wins:

1. a loose file in the mod folder (for example `MyMod\data\ini\weapon.ini`), with any upper or lower case;
2. the mod folder's `.big` files, the one whose name sorts **last** (case-insensitive) winning. That is why mods name their archives
   `!!!...` or `zzz...` to win, and `___...` to lose;
3. the mod archive given as a file;
4. the RotWK 2.01 archives, then the BFME2 1.06 archives.

New INI files in a mod (loose or in an archive) are loaded like retail's. For example, a new `data\ini\object\...\myunit.ini` adds its
objects.

## What OpenBFME checks

- The game files must still be clean 2.01. A loose file in the RotWK install folder that would override a game archive while a mod is
  loaded is refused: move it into the mod folder.
- The mod is fingerprinted when it is loaded: every archive and every loose file, by name, size and MD5. Editing a mod file while the game
  runs is an error; restart instead.
- **What has to match to play together (profile 3, lane PROFILE-3; profile 4 adds the game edition).** Lobbies, replays and saves compare the
  game edition (RotWK 2.01 or BFME2 1.06) and what the simulation reads: every
  file under `data\ini\`, `data\scripts\`, `bases\` (the AI's base layouts) and `libraries\` (the AI's script libraries), every
  file in a map's folder except its pictures and strings (the map, `map.ini`, `scripts.lua` ...), and every model under `art\w3d\`, as
  the game resolves them with the mod loaded. A test traces every file a retail game and a mod game read and fails on any file outside
  that list. On top of that they compare the mod's engine features. The mod's name, its folder and its other files (textures, sounds,
  music, videos, strings, the menus' and HUD's art: Apt files) don't count. Command buttons and command sets are in `data\ini\` and do count.
  - Two players with differently named copies of the same mod play together.
  - A player with a mod that changes only textures, sounds, music, videos, strings or the menus' and HUD's art plays with a player without it.
  - A mod that changes a model (`art\w3d\*.w3d`) has to match, even if it only changes how the model looks: the simulation reads models
    (a projectile's launch bone, a wall's footprint). Such a player plays only with players who have the same model files. Asset packs
    (below) are the way to change how a model looks without this.
  When the game data differ, the refusal names both players' mods and the archives that differ. The mod's name and fingerprint still travel in the LAN
  START, the replay and the checker's report.

## One-click mods in the launcher (lane MODS-3)

The launcher's **Mods** screen installs Rise of the Witch-king mods from the All In One BFME Launcher's workshop (bfmeladder.com, the
service the game files come from: docs/AIO.md), lays each one out the way `tools/mod/aio_package.py` does, and starts the game with it.

- **The list.** Nothing is asked of bfmeladder.com until you press *Load the list*. The launcher then reads the workshop's patches, mods
  and enhancements for RotWK (types 0, 1, 2) and the file list of every package and of what it depends on, and keeps the result for half
  an hour (`mods/catalog.json`; *Refresh* reads it again). Enhancements are listed under the package they extend; one that extends the
  original game is listed on its own.
- **Ready or not.** A package is **ready** when none of its layers carries an engine edit. It **needs engine features** when one does
  (`game.dat`, `game2.dat`, `file.dat`, `lotrbfme2ep1.exe`, a `.dll` or an `.asi`). The screen names each file and the layer it comes
  from, for example "Patch 2.02: lotrbfme2ep1.exe". OpenBFME never runs those files. When OpenBFME knows the file (by MD5, see *Mods that
  change the game program* below) Play passes `--mod-engine=<md5>` and the game turns on the features that stand in for it; an unknown
  one stops the start with a message naming the file.
- **Install.** The first download asks first: the files come from bfmeladder.com, are made by their authors, and have the size shown.
  The answer is kept. The layers go into `<launcher data>/mods/<guid>/install` (the game-folder files, passed with `--mod-install=`) and
  `<launcher data>/mods/<guid>/mod` (a type 1 mod's own folder, passed with `--mod=`). Each file is downloaded to `.part`, resumed with
  Range (*Pause* / *Resume*), checked against the MD5 the service lists, then renamed. Files the layout no longer has (an older version,
  an enhancement you unticked) are removed afterwards. `openbfme-aio.json` records the layout: the tool's schema `openbfme.aio-package 1`
  plus `enhancements`. Nothing is written outside that mod's folder, and the game folders are never touched.
- **Left out.** A tool's `.exe` / `.msi`, the files the AIO launcher never installs, maps (type 3, not supported yet), and the files of a
  layer for another game (a BFME2 patch belongs in the BFME2 folder, which is not mounted from a mod). The record lists each one.
- **Play with.** You pick one mod, or *The original game*, and the enhancements it was installed with (`mods/active.cfg`). Play then
  passes its folders to the game. A picked mod that is not completely installed, or whose ticked enhancements are not the installed
  ones, stops the start with a message. It never starts without the mod. BFME1 mode passes no mod.
- **Remove** deletes `mods/<guid>/` and nothing else.
- Command line: `--mods-list[=refresh]`, `--mod-get=<guid> --mod-consent [--mod-with=<guid>,...]`, `--mod-use=<guid>|none`,
  `--mod-remove=<guid>`, `--mod-args` (launcher/scripts/main.gd). Tests: `tools/release/test_mods.py`, on a made-up catalogue
  (`launcher/tests/fixtures/mods/catalogue.json`) served by a local stand-in.
- Unlike the base games, mods have no pinned table: the service's MD5 is the check. A file the service lists with Size 0 (it does so
  for some real archives) takes its size from the server's length headers.

## Mods that change the game program (lane MODS-3)

Some mods ship their own `game.dat` (the program `lotrbfme2ep1.exe` starts). OpenBFME never runs it. Each modified program the All In
One workshop carries was compared with the retail one (logs/mods-engine-edits-catalogue.md), and every change that matters to the game is
rebuilt in OpenBFME as a named feature, off unless that mod is loaded (`Common/ModEngineFeatures.h`):

| program (MD5) | what OpenBFME does |
|---|---|
| Edain Unchained 4.4.3 `game.dat` (5c31f503...) | the `edain-unchained.*` features below |
| Patch 2.02 / 2.02 Delayfix `lotrbfme2ep1.exe` before 9.8.5 | nothing to do: install checks and EA's frame pacing, no game rule |
| Patch 2.02 9.8.6 `lotrbfme2ep1.exe` (fc32e4c4...) | `edain-unchained.commandset-limit` and `edain-unchained.observer-command-range` (the same patches as Edain's), `patch-202.hold-ground-keeps-move` and `patch-202.building-limit-counts-phantoms`; the rest is not rebuilt yet, see below |
| Edain Völker 1.7 `game.dat` | nothing to do for the game rules: frame pacing and desync reporting |
| RJ-RotWK launcher and its `file.dat` | nothing: a launcher, not the game |

The Edain Unchained features: `herobar-kindof` (KindOf HEROBAR / HEROBAR_GROUP), `herobar` (those objects in the hero bar, one
cycling slot per HEROBAR_GROUP type), `commandset-limit` (command sets of 64 slots), `commandset-button-upgrade` (CommandSetUpgrade
`CommandButtons = Name[:slot] ...`), `object-image-upgrade` (the ObjectImageUpgrade module: a new portrait / button image),
`spell-store-upgrade` (PlayerTemplate `PurchaseScienceCommandSetUpgrade = <upgrade> <command set>`), `queue-ignore-cp` (CommandButton
`QueueIgnoreCP`), `fire-at-attacker`, `large-group-bonus` (TriggeredBy / ConflictsWith / RequiresAll* / CountLooseObjects),
`science-prereqs` (a PrerequisiteSciences may name a later science), `spawn-union` (every SpawnBehavior of an object serves),
`share-experience-all`, `trigger-recharge-list`, `unique-production-id` (one production id counter for every building),
`hero-recruit-parallel` (a hero not ready does not hold the queue), `horde-exit-absorption`, `foundation-rebind` (a ReplaceSelfUpgrade
keeps its plot), `multi-execute-gate`, `description-timers` (cooldown / build / research time in the button help),
`upgrade-description` and `observer-command-range`.

Not rebuilt, because no Edain data or map uses them yet: the PRODUCTION_MONEY / _UNIT / _UPGRADE / _CONSTRUCTION modifiers and desert
weather (SAND, DESERT). The hero bar's 32 slots are inert (Edain keeps the retail 16-slot movie). Its render and crash-dump fixes are
Windows/DirectX fixes the port does not need.

Patch 2.02 9.8.6 starts with its features on: Edain's two above and `hold-ground-keeps-move` (choosing Hold Ground no longer stops a
unit that is walking; an idle one is still idled, as before) and `building-limit-counts-phantoms` (a building a builder is still walking
to counts toward its limit, so a second builder cannot be sent to build one past it). The game names what is still missing (stop
S-5304); it plays differently from the original 2.02 there:

- Game rules: units leave a container together on *Evacuate*, and up to 5120 upgrades (OpenBFME holds 2048).
- Interface and replays: selecting every building of a kind and giving orders to all of them, chat and muting in replays, replay pause, the map search, hotkeys and
  text shortcuts, the camera zoom reset, and the new settings (resolutions, 30 / 60 FPS, the Delay Fix switch).
- War of the Ring with 8 players, online, and without a host for land transfer.

Its reworked settings menu (`apt/Options.big`) needs the game program's own settings code, so OpenBFME leaves that one archive of the mod
out and keeps the original game's; the mount notes it. Without that, OpenBFME's settings menu drew broken and could not be left from the
main menu.

The active features are part of the game's identity: two players with different engine features do not join each other, and a replay
names them.

## Not yet

- **Ordering several mods** at once, and a mod started directly from the game (without the launcher) does not get the launcher's pick.
- **Age of the Ring** and other programs OpenBFME does not know yet stop with a message naming the file.
- The mod corpus test (`OPENBFME_MOD_CORPUS`) mounts every package laid out by `tools/mod/aio_package.py`, turns on the features of its
  programs and loads its objects through the retail parsers. Most remaining messages are the mods' own data errors, which retail also
  meets (logs/mods1-report.md lists them per mod). It also loads every Apt movie of every package (the menus and the in-game screens,
  MODUI-1), and `tools/mod/test_modui1_shell_screens.py` walks the menus of each package that ships its own Apt movies (Skirmish with its
  lobby, Options, LAN, Online, Replays, Load, Create-a-Hero) and fails on any screen 2.01 shows but the mod's does not.

## OpenBFME presentation mods

Open **Mods → OpenBFME mods** in the launcher or **Options → Graphics → Christmas mode** in the game.
Changes take effect after restarting the game. The launcher rereads the selection when you open Mods or return
to the launcher. Scripts run with your permissions. Install only mods you trust.

The game and launcher share `user://openbfme-mods/enabled.txt`, one ID per line. An empty file turns everything off.
For one run, `--openbfme-mod=<id>` adds an ID and `--no-openbfme-mods` overrides every selection. The older
`--godot-mod=<id>` spelling also takes IDs. A path cannot enable a mod.

Place a mod under `user://openbfme-mods/<folder>/` with a manifest named `openbfme-mod.json`.
Use a unique lowercase ID with letters, digits, underscores or hyphens, starting with a letter or digit.
The ID in the manifest controls selection. Built-in IDs such as `christmas` are reserved.
If two mods claim the same ID, neither loads. Symbolic links are refused.

```json
{
  "format": "openbfme.mod 1",
  "id": "winter_banners",
  "scope": "presentation",
  "editions": ["rotwk", "bfme2"],
  "entry": "banners.gd",
  "model_pack": true
}
```

List each supported edition explicitly (`rotwk`, `bfme2` or `bfme1`). Use a relative path to a GDScript
that extends Node and can start without arguments. The optional boolean `model_pack` adds
`user://openbfme-mod-packs/<id>` at startup. Only the mod's own switch controls that folder and its contents.
See [Middle-earth Christmas](../godot/openbfme-mods/christmas/README.md) for the launcher's download, local builds, edition checks,
migration from the standalone pack and a mixed multiplayer test.

## Asset packs: drag-and-drop HD models and textures

An asset pack is a folder of replacement art. Drop it into the `asset-packs` folder of OpenBFME's user data folder (one subfolder per pack),
or start OpenBFME with `--asset-pack=<folder>`. The launcher's **Mods** screen lists the packs there under *Asset packs*. Each pack has an
**On** box (a pack turned off is named in `asset-packs/disabled.txt`, which the game reads too) and the screen has an *Open the folder*
button. `--asset-packs`, `--asset-pack-on=<name>` and `--asset-pack-off=<name>` do the same from the command line.

- A file named after a game texture replaces it: `gumaarms.dds`, `gumaarms.tga`, `gumaarms.png` or `gumaarms.jpg` all replace the texture
  `GUMaArms`, wherever the file sits in the pack and whatever its case. Higher resolutions are fine. Packs replace the textures of models,
  particles, building bibs and shadow decals, roads, rivers, water and the sky.
- The team-colour masks can be replaced too: `hc_gumanatarms04.png` replaces the `HouseTexture` that `housecolor.ini` names for a texture. A
  pack that lays out a unit's texture anew needs its own. Alpha says where the team colour goes, red how bright it is there. Save it as
  a 32-bit PNG or TGA: a compressed DDS is not recoloured.
- A file named after a game model file replaces it: `gumaarms_skn.w3d`. A replacement model has to keep the original's skeleton: the same
  bones in the same order with the same parents, the same models (HLODs) on the same skeleton, and the same animations. When the game
  starts it checks each pack model against the file it replaces. A model that does not fit is left out, and the start log names it and
  says why ("RELEASE asset packs: ... does not fit ..."), so the game's own model is drawn and the rest of the pack still loads. A pack
  file that is not a W3D file at all stops the start.
- **Lighter versions for large battles.** The games ship many soldiers three times: `gumaarms_skn.w3d`, a lighter `gumaarms_sknm.w3d` and the
  lightest `gumaarms_sknl.w3d`. A pack that brings a more detailed soldier should bring all three. Members of a horde whose draw module says
  `StaticModelLODMode = Yes` are drawn with the version that fits their size on the screen: the most detailed one whose average triangle
  still covers 4 pixels. Their shadow uses the version that fits the shadow map. All three need the same parts on the same bones (one part
  may have another name) with the same materials, and the lighter ones must come from the same pack. If the pack has the full model only, it is
  drawn at every size, because the game's own lighter files would show another soldier.
- **Which file wins.** The base game, then `--mod-install`, then `-mod`, then the asset packs. A pack draws over a mod's file of the same
  name too, and is checked against the mod's model. Ordinary packs load in folder-name order, then presentation mods' packs in activation order,
  then the `--asset-pack` ones. The later pack wins. One pack holding two files for the same asset is an error that names both.
- **Online is permissive (lane SDK-1c, the owner's choice, 2026-10-27).** Every game uses your packs, LAN and online too, and other
  players may use different packs or none. Packs only change what is drawn: the simulation never reads them, so players with different
  packs stay in lockstep. There is no allowlist and no review: the only files left out are the ones that would break the game itself, a
  model that does not fit the skeleton (above) and a file that cannot be read, and the start log and the launcher's card name them
  ("26 models not used ...", with the reasons behind Details; written to `asset-packs/report.json` at every start). The honest limit:
  a pack can change what one player sees and another does not. Since profile 3 the game's record carries one line per pack in use
  (`pack <name> <files> <sha256>`, in the LAN START and the replay; the replay checker reports packs that differ). These lines never
  refuse a game. They keep honest players honest; they don't catch a renderer cheat. A modified client can draw whatever it likes, and the replay checker sees what a client plays (the game
  state), not what it draws. A pack may hold only models, textures and its own text (`.txt`, `.md`, `README`, `LICENSE`); any other file
  refuses the whole pack. Only drawing reads the packs, and the game logic keeps reading the original files.
- **From a mod's HD archive.** `python3 tools/mod/asset_pack_from_big.py <archive.big> <new folder>` copies the models and textures of
  an archive into a pack and lists what it leaves out. For example, the All In One launcher's *RotWK 2.02 HD Edition* gives 503 models
  and 466 textures. Over the original 2.01 game, 477 of its models fit. The other 26 are its redesigned citadel, statues and barracks
  damage states, which need 2.02's own data, so they are left out.
- Not replaced yet: terrain tile textures (they are cut into the map's texture atlas at the original size), UI (Apt) textures, and model
  formats other than W3D (glTF is planned, with automatic skeleton mapping and LODs).

## The modding SDK (planned)

The SDK only ever adds files that retail never reads, so it cannot change what a retail mod means (docs/ARCHITECTURE-MODS-UBER.md on the
arch1 branch, section 3). Planned in this order:

- the rest of the asset packs: terrain tile and UI textures, glTF models with skeleton mapping and automatic LODs;
- editable menus, images and settings;
- mod scripting (an earlier Luau prototype is archived at tag `archive/luau-2026-12`), namespaced INI extensions, hot reload and an inspector.
