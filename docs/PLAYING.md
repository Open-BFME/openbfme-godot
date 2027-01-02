# Playing OpenBFME

The player guide: installing, the launcher, updates, logs, controls, known
issues and troubleshooting. For what OpenBFME is and what works, see the
[README](../README.md).

OpenBFME is an unofficial, fan-made rebuild of The Rise of the Witch-king
2.01. It plays on the game you have installed (or the launcher downloads it) and never changes your game
files.

## Contents

- [What you need](#what-you-need)
- [Installing](#installing)
- [The first start](#the-first-start)
- [Updates](#updates)
- [Logs](#logs)
- [The free camera](#the-free-camera)
- [Options](#options)
- [The hero bar and selection](#the-hero-bar-and-selection)
- [Skirmish rules](#skirmish-rules)
- [Skirmish games](#skirmish-games)
- [Saving and loading](#saving-and-loading)
- [Controls](#controls)
- [Online play (test feature)](#online-play-test-feature)
- [Known issues](#known-issues)
- [Troubleshooting](#troubleshooting)
- [Reporting a bug](#reporting-a-bug)

## What you need

- **The Rise of the Witch-king, patched to 2.01**, and **The Battle for
  Middle-earth II, patched to 1.06**, in any language. RotWK always needs
  BFME2 next to it, as in the original. All In One launcher installs work.
  A disc install patched with EA's official patch
  (`LotrBfMe2EP1-131073-english.exe`, which updates `INI.big` and `Maps.big`
  in place; the All In One package ships them unpatched with
  `_patch201ini.big` and `_patch201maps.big` next to them) is accepted too.
  The discs' `Data1.big` (fonts, scripts, built-in heroes) holds other builds
  of its three fonts than the All In One one; OpenBFME knows both. If the game
  still names an entry of your unmodified `Data1.big` that it does not know,
  please report it. With a source checkout and Python 3, Windows users can run
  `py -3 tools\release\big_entries.py "games\RotWK\Data1.big"` from the
  checkout root (Linux: `python3 tools/release/big_entries.py games/RotWK/Data1.big`);
  replace the relative game folder with yours. This lists the entries to post.
  A mix of the two layouts (a half-patched install)
  is refused with the files named.
  Games started from a disc install and from an All In One install do not
  match: players on different layouts cannot join each other's LAN games or
  play each other's replays (the lobby says whose game files differ and that
  both players need the same install), because OpenBFME has not yet shown
  that their patched files are byte-identical (S-4700).
  No games installed? The launcher's **Download the games** gets both from the
  All In One BFME Launcher service (BFME Foundation, Patch 2.22 team): about
  8.6 GB, with Pause, Resume and Cancel. Every file is checked against
  OpenBFME's list of the 2.01 / 1.06 files, and the game offers the folders on
  its first start. It is on the launcher's **Game files** page; to hide it,
  turn off *Offer to download the games* in Settings. Its **Language** picks
  the game's text (and speech) language, and **Voices** can pick another
  language's speech: English, Dutch, French, German, Italian, Norwegian,
  Polish, Spanish or Swedish (Turkish and Russian are not offered: the
  service does not list the sizes of some of their files). It starts in the
  language of the games already found, and remembers the choice.
- **Windows 10 or 11** (64-bit) with a graphics card that supports Vulkan or
  Direct3D 12, **x86-64 Linux** with Vulkan graphics (Mesa or the
  proprietary drivers), or **macOS 13 or newer on Apple Silicon** with Metal.
  The Mac package is not an Intel/Rosetta build. On Linux the game folders
  can be inside a Wine or Proton prefix.

## Installing

There is **one download per system**. It holds the game and the **OpenBFME
Launcher** together, and the game in it is ready to play: nothing else is
downloaded first.

1. Download the file for your system from
   [GitHub Releases](https://github.com/Open-BFME/openbfme-godot/releases):
   `openbfme-<version>-windows-x64.zip` or
   `openbfme-<version>-linux-x64.tar.gz`, or `openbfme-<version>-macos-arm64.zip`.
   The other files of a release are
   used by OpenBFME itself; you don't need them.
   To check the download, compare its SHA-256 with the release's
   `SHA256SUMS-<version>.txt` (Linux: `sha256sum -c --ignore-missing
   SHA256SUMS-<version>.txt`; Windows PowerShell: `Get-FileHash <file>`).
   Everything OpenBFME downloads after that, it checks by itself.
2. Unpack it into a folder you can write to (not `Program Files`: the
   launcher updates itself in its own folder). On Linux use `tar -xzf`, which
   keeps the programs executable; if your archive tool lost that, run
   `chmod +x OpenBFME.x86_64 OpenBFMELauncher.x86_64`.
3. Start either program:
   - **the game**, `OpenBFME.exe` or `./OpenBFME.x86_64`, to play at once;
   - **the launcher**, `OpenBFMELauncher.exe` or
     `./OpenBFMELauncher.x86_64`, for the news, the settings, older versions
     and the games download, and **Play**.

   On macOS, keep the sibling **OpenBFME.app** and **OpenBFME Launcher.app**
   together and open either in Finder. These apps are ad-hoc signed, not
   Developer ID signed or notarized; follow the package's first-open instructions.

   On Windows, SmartScreen may say *Windows protected your PC* because the
   executables are not code-signed yet: choose **More info**, then **Run
   anyway**. Windows asks this once per new file.
4. The first start asks for your game folders (next section).

On Windows and Linux, whichever one you start keeps OpenBFME up to date
(see [Updates](#updates)). Already have the launcher from an earlier build?
You don't need to download anything: it updates itself and the game.
The Mac package has the separate update requirements below.

During alpha (`0.x`), everyone uses the unified **Nightly** channel by default
(a build of everything merged, published twice a day, which also includes
numbered milestone releases). Older numbered releases (such as Alpha 0.4.12)
live on **Stable**, and you can switch channels in Settings at any time.

The menu on the left has **Play** (the installed version, whether it is up to
date, your games and What's New from the version's release notes), **News**
(the notes of every release), **Multiplayer** (online identity and friends;
LAN games are in the game), **Mods**, **Game files** (where your games are: *Show
folder*, *Choose again* makes the game ask on its next start, and the games
download) and **Settings** (General: the channel, the free camera, updating
by itself, the games download; About & logs: the versions, the log folder,
older releases).

Updates download in the background, while the launcher is open (it looks
again every hour) or while you play: **Play** keeps working during a download
and starts the installed version, and the new version is used from your next
Play on. Turn off *Update automatically in the background* to update only when
you press **Update**. Downloads show one progress bar with the speed and the
time left, and **Pause** / **Cancel**. A version that is being played is never
removed by an update.
Errors come with **Copy details** and **Open log folder**. The launcher never
shows your user name or home folder: paths read `~/...` (Linux) or
`%USERPROFILE%\...` (Windows).

The launcher keeps its files here:

| | Launcher data folder |
|---|---|
| Windows | `%APPDATA%\OpenBFMELauncher` |
| Linux | `~/.local/share/OpenBFMELauncher` |

Inside it, `versions/` holds the game versions installed by updates (the two
newest are kept, plus one you picked), and `launcher.log` records what the
launcher did. The game that came in your download stays in the folder you
unpacked and is never changed.
To remove everything, delete the folder you unpacked and this data folder.

## The first start

When the game starts for the first time it looks for your RotWK and BFME2
folders: in the registry entries the original installers and the All-in-One
launcher write, in the installers' default folders, and on Linux also inside
Wine, Proton (Steam), Lutris, Heroic and Bottles prefixes. It shows what it
found; confirm the folders or choose them with **Browse...**.

It then checks every game archive (size and MD5) against the list of the
2.01 / 1.06 files. The game's language is taken from its `lang` folder
(`lang/German.big` means German): the language-independent archives are the
same in every language and are checked as always, and the language's own
archives (`lang/<Language>.big`, `<Language>Audio.big` and the patch's
`<language>patch201.big` / `<language>patch105.big`) are checked against the
known MD5s of that language: English, Dutch, French, German, Italian,
Norwegian, Polish, Russian, Spanish, Swedish and Turkish, as the All In One
BFME Launcher service lists them (the German ones were also checked against a
German retail install). The speech archive can be another language's: a
folder with `lang/German.big` and `lang/FrenchAudio.big` plays German text
with French voices. A language OpenBFME has not checked yet is accepted too:
its language files must be there and be valid game archives (a missing or
damaged one is still refused), and the game shows a warning when it starts.
The warning says what that can mean (some text may look wrong, and in rare
cases the game can crash) and that you can still play online with players
who have the same language files. Its **Copy details** button copies the
language, the file names, their sizes and checksums: post them in the OpenBFME
Discord's `#feedback` channel or in a GitHub issue (see
[Reporting a bug](#reporting-a-bug)) so we can check that language for
everyone. Tick *Don't show this again for this install* to hide it for those
folders (it comes back if the language files change; the choice is kept in
`language-warning.cfg` in the game's data folder). The same details are in the
session log. Set `OPENBFME_STRICT_LANGUAGE=1` to refuse such an install
instead. `Data1.big` (fonts, scripts and the built-in
Create-a-Heroes) is checked file by file inside it, because the disc and All
In One copies of it differ. This takes about a minute the first time and is
cached afterwards. The folders are remembered in `install-paths.cfg` in the
game's data folder (see [Logs](#logs) for where that is); delete that file to
choose again.

OpenBFME only reads your game files. Network use also includes optional game
downloads, online player counts, identity and friends, lobby and relay play,
Quick Match, tournaments and statistics. **Share my game results for statistics**
is on by default in Options > OPENBFME > Online; turn it off to stop uploading
LAN and online game summaries. Crash reporting separately asks for consent.
See [Online play](#online-play-test-feature).

## Updates

**macOS:** the current arm64 builder produces an unsealed package. Open
**OpenBFME.app** directly to run it; launcher **Play** needs an approved signed
payload inventory. Its SHA-256 sidecar checks download integrity, not an
official release signature. Signed Mac updates use a separate manifest and
replace both apps together when the launcher restarts; they are deferred while
the game is running. A signed update manifest does not seal an initially
unpacked package. The older unstable preview supports manual updates only.
See [MACOS.md](MACOS.md) for the package and signing requirements.

**Windows and Linux:** both programs keep OpenBFME up to date, through the same updater (the
launcher's):

- **Started the launcher?** It looks for a newer build at every start and
  every hour while it stays open.
- **Started the game directly?** It asks the launcher next to it, without
  opening its window. If a newer version is already installed, that version
  starts instead. Then the launcher looks for an update in the background
  while you play, and a line in the top right corner of the menu says what it
  found: up to date, downloading, installed for your next start, or why it
  was skipped.

A newer version is never put in place while you play: it is used **from your
next start**. Starting the game never waits for the network: offline, or when
GitHub can't be reached, it starts at once with what you have and says why.
To start the game without the check, add `--no-update-check`. A game-only
folder (no launcher next to the game) does not update.

Before it starts the launcher, the game checks that it is the signed one of
your download (or a signed update of it). The launcher checks the game's folder
the same way before **Play**: a changed file is refused, by name.

At every check the launcher asks GitHub for the releases of your channel. A
new build is downloaded (an interrupted download resumes next time) and
**verified before anything runs**:

- every release carries a manifest signed with the OpenBFME release key
  (Ed25519); the launcher accepts only a manifest whose signature matches the
  key built into it;
- the downloaded package's size and SHA-256 must match the manifest, and
  every unpacked file must match the manifest's list;
- before **Play**, every file of the installed version is checked again; a
  changed version is never started, and the launcher offers to download it
  again.

While the launcher stays open it checks again every hour. An update downloads
in the background: **Play** keeps working and starts the version you have
until the new one is installed, and a version that is being played is never
replaced. To update only when you press **Update**, turn off *Update
automatically in the background* in Settings > General. Only one launcher
runs at a time; starting a second one says the first is already open.

A package that fails any check is deleted and nothing is installed. The
launcher never installs an older version by itself; to go back, use
Settings > About & logs (*Play this version*, or *Install* an older release). Offline, or when GitHub's
hourly limit is reached, it says so and plays the newest installed version.

The updater uses HTTPS release downloads. The launcher also contacts the online
lobby for player counts and social features, account providers when you choose
to link or restore an identity, and the game-download service when you request
a download. These are separate from the update check.

The full design is in [RELEASE.md](RELEASE.md#the-launcher-launch-1).

## Logs

Every run of the game writes its own log file, `openbfme-<date>-<time>.log`.
The 20 newest are kept. Your user name and home folder are removed from every
line.

| | Game data folder | Logs |
|---|---|---|
| Windows | `%APPDATA%\Godot\app_userdata\OpenBFME` | `...\logs\` |
| Linux | `~/.local/share/godot/app_userdata/OpenBFME` | `.../logs/` |

The same data folder holds `install-paths.cfg`, `Options.ini` and your
replays.

You don't have to find the folder by hand:

- **Logs**, next to the version number in the top right corner of the menus,
  opens the folder;
- every error and crash message has an **Open log folder** button that opens
  the folder with that log selected;
- after a crash, the next start tells you which log belongs to the crashed
  run;
- from the command line, `OpenBFME.exe --open-logs` (or
  `./OpenBFME.x86_64 --open-logs`) opens the folder without starting the game.

On Windows, `OpenBFME.console.exe` shows a console window. Its text is **not**
filtered and can show your Windows user name: always send the log file, not a
copy of the console.

## The free camera

The original game limits how far the camera zooms out. OpenBFME lets you zoom
out **2.5 times as far** by default: OPENBFME, Camera tab, **Max zoom-out**
(Original, 1.5x, 2x, 2.5x, 3x; `OpenBFMEMaxZoomOut` in `Options.ini`,
`-- --zoom-out=1` for the original limit). A game still starts at the
original height; the mouse wheel takes you higher. Past the map's edge the
ground fades to black, as the original game draws it.

The optional **free camera** goes further: it lets you zoom out to the whole
map. Both are OpenBFME additions, not part of the original game; the free
camera is off by default. They change only the camera; the game itself plays
the same.

- In the launcher: Settings > General, turn on **Free camera**. It
  applies the next time the game starts.
- In a game: **Ctrl+Z** turns it on and off.
- On the command line: `-- --free-camera`.
- In `Options.ini`: `OpenBFMEFreeCamera = yes`.

## Options

The original **Options** screen is the game's own, and its settings now take
effect: **Graphics** (the detail level and **Custom Settings**) sets the particle
limit, the texture quality (for models loaded after the change, so from the
next game) and whether every health bar shows; **Brightness** brightens or
darkens the picture; **Scroll Speed** sets the camera's scroll speed. The
detail rows OpenBFME cannot draw yet (model, animation, shadows, terrain,
water, shader detail) are greyed out on the Custom Settings page, and so are
**EAX3** and **High Audio Quality**. **Movie** volume works. A texture quality change shows
from the next game you load. The **Resolution** row says where the window size
is set: OPENBFME, Display tab.

OpenBFME's own options are an addition: in **Options** (from the main menu, or
from the game menu during a game) press **OPENBFME** in the bottom left
corner, above Cancel. The OpenBFME settings take the place of the three
panels; the tabs are on the left: **Display** (also **Widescreen view**:
Original is the original game's view, which shows less from top to bottom on
screens wider than 4:3; Wider shows the 4:3 view from top to bottom and more
to the sides), **Graphics** (the original detail rows, anti-aliasing,
anisotropic filtering,
soft particle edges), **Camera** (scroll speed, edge scrolling,
rotation speed, max zoom-out, the free camera, inverted drag scrolling, keeping
the mouse in the window), **Interface** (when health bars show: **Always (all
players)** shows every unit's and building's bar, yours and the enemy's; the
original health-bar and mouse options, a game clock, interface scale and main
menu style), **Audio** (the original volume sliders, master volume, mute in
the background, output device), **Online** (results sharing, ping and social
privacy), **Mode** (Original or Enhanced) and **Controls** (the game's
hot keys, read only). OpenBFME additions have their own defaults, including
max zoom-out (2.5x), soft particles, the ping wheel and results sharing. Every
change shows at once;
**Accept** keeps it and **Cancel** or **Esc** puts back what you had (both
return to the Options screen), **Reset to defaults** sets the defaults. Point
at a setting to read what it does. OpenBFME-specific game options are kept in
`Options.ini` as keys starting with `OpenBFME`; the original game ignores them.
Original detail and volume settings retain their original keys, Display settings
use `openbfme-display.cfg`, and social privacy choices are saved to the lobby.
The full list is in
[OPTIONS.md](OPTIONS.md).

### Display tab

| Option | Choices | Default |
|---|---|---|
| Window mode | Windowed, Borderless window, Fullscreen | Windowed |
| Resolution | the window's size: common sizes that fit your monitor, and the monitor's own size | the size the window has |
| Vertical sync | On, Off, Adaptive | On |
| Frame rate limit | Off, 30, 60, 120, 144, 240 fps or a custom number | Off |
| Show the frame rate | frames per second and the frame time in the top-left corner | off |
| Render scale | 50% to 100% of the window's pixels for the 3D view (menus and the HUD stay sharp) | 100% |
| Upscaling | Bilinear, AMD FSR 1, AMD FSR 2 | Bilinear |

- **Fullscreen** is exclusive full screen on Windows; on Linux it is the same
  as **Borderless window**. Both cover the monitor at its own resolution, so
  *Resolution* only applies to a window; lower the *Render scale* instead.
- **FSR 1** sharpens a lower render scale; **FSR 2** also smooths edges, even
  at 100%. The game uses Godot's Forward+ renderer, which has both. (With
  Godot's Mobile renderer only FSR 1 would be offered, with Compatibility
  only Bilinear.) FSR 3 and DLSS are not available yet.
- **Keys** (OpenBFME only; no original key uses them): **F11** shows or hides
  the frame rate, **Alt+Enter** switches between a window and full screen.
- The settings are kept in `openbfme-display.cfg` next to `Options.ini` in
  the game's user folder (see [Logs](#logs) for where that is). For one run,
  `-- --res=1280x720`, `-- --vsync=off`, `-- --max-fps=60` and `-- --fps`
  override them without changing the file.

## The hero bar and selection

- **The hero bar** runs along the bottom of the screen, beside the Palantir.
  Its first button is your builders: it shows how many are idle, and a click
  selects the nearest idle one. Each of your heroes follows with their
  portrait, health and rank. Click a portrait to select that hero; click it
  again while the hero is the only one selected to move the camera to them.
  The last button selects all your heroes. The original's keys for "select
  nearest builder" and "select all heroes" (from your CommandMap.ini) do the
  same. A hero who dies leaves the bar and is revived from the fortress, as
  in the original.
- When one of your heroes arrives, comes back or falls, a box with its picture
  says so for two seconds (RotWK and BFME2 data).
- **Selection rings.** Selected units show the original's ring under them in
  your colour; a battalion gets one outline around all its soldiers, a hero
  the rune ring. Pointing at a unit without clicking shows no ring, and
  buildings get none, as in the original.
- **Build bubbles.** A selected building shows its buttons (units to train,
  upgrades, the fortress's heroes) as round bubbles around it. Right-click a
  cancelable unit or hero bubble to cancel what it queued; upgrade cancellation
  is not implemented yet.
- **The builder's side panel.** With a builder selected, the buildings it can
  build are listed in the carved side panel.
- **Help boxes.** Hold the pointer over a bubble or a Palantir button to see
  its name, key, cost and description.
- **Autocast.** Right-click a hero's ability button on the Palantir to let the
  hero use that ability by themselves: the button glows while autocast is on,
  and the hero casts it when a target comes in range and the ability is
  ready. Right-click it again to turn it off. A left click still casts it
  once, as before.

## Skirmish rules

The skirmish lobby's **Rules** tab is the original's: the starting
**resources** (500 to 4000, 1000 by default), the **command point** limit
(from a third of the normal limit up to 100 times), and whether **custom heroes** (Create-a-Hero) and **ring heroes** are
allowed. The rules travel with a LAN game and are kept in its replay.

**Legendary Heroes** is an OpenBFME addition on the same tab, off by default
and not part of the original game: every player's heroes get 2, 3 or 4 times
their health, take less damage and hit harder. The loading screen names the
rule when it is on. A game with it on plays differently from the original;
with it off nothing changes.

**Cheat Mode** is another OpenBFME addition on the same tab, off by default and
offered in skirmish, LAN and Open Play games (never in Quick Match). When the
host ticks it, the host can give resources, spawn units and heroes, level
heroes, reveal the map or end the game from the in-game menu (Esc, then CHEAT
MODE). Everyone sees it: the game list tags the game before you join, and every
action shows up as a message line for every player. A Cheat Mode game never
counts in statistics. Details and the command list: [CHEAT_MODE.md](CHEAT_MODE.md).

## Skirmish games

- **Your profile.** The first time you open Skirmish, the game asks for a
  profile name, as the original does. The name is kept for your next games.
- **The loading screen** shows every player's name, team, army and rank icon
  while the map loads. A campaign mission loads behind its own picture.
- **How a game is won.** As in the original, you are out when your last
  building falls: builders and armies left in the field don't keep you in
  the game. The last team standing wins.
- **Sandbox.** Put every player on one team (or play alone) and the game
  starts in sandbox mode: nobody wins, so you can build and try things for as
  long as you like. A player who loses every building is still defeated.
- **Placing a building.** The preview follows the pointer as in the original:
  in your colour and see-through, playing the building's animation, red with
  a red base where it can't go. A harbour snaps to the shore. Hold the right
  button and drag to scroll the map while you place; a quick right click
  cancels the placement.
- **The computer opponent** builds heroes, uses its spell book, and lets its
  heroes and units use their powers.

## Saving and loading

You can save a skirmish against the computer or a campaign mission and load
it later, from the same screens as the original.

- **Saving.** Press Esc in the game and choose **Save**. The save page lists
  your saved games. Type a name (or keep the suggested "Saved Game 2" and so
  on) and press Save; choosing an existing save overwrites it after asking.
  "Game Saved" confirms it, and its Ok takes you back into the game. Cancel
  or Esc on the save page goes back to the menu.
- **Loading.** Choose **Load** in the same menu, or **Load Game** in the main
  menu. Pick a save and press Load. Over a running game you're asked first,
  because that game is lost.
- **Loading a saved state.** New saves include a snapshot restored directly at
  the saved frame. Earlier log-only saves replay their orders at full speed
  behind "Catching up with the saved game" before handing control back.
- **Saves require a compatible engine and game data.** A save from a different
  engine identity or with different game data or rules is refused; the Load
  page tells you why. A version label alone does not determine compatibility.
- **Where they are.** Saves go into the original game's Save folder in your
  user data folder (the one with your Create-a-Hero heroes), as `.obfmesave`
  files, so the original game never sees them.
- **Campaign missions** save the same way, on the Campaign page. Loading one
  plays the mission's orders again and the campaign goes on from there.
- **Between campaign missions** the original campaign screen comes after the
  score screen. After a won mission the game saves automatically ("Auto Save
  for" and the next map, in the automatic saves list of the Load page) and the
  screen names the next mission: **Next Mission**, **Save**, **Load** or
  **Main Menu**. After a lost one it offers **Replay Mission**, **Load** or
  **Main Menu**. Saves made on this screen, and the automatic save, bring you
  back to it, also after an update. To continue a campaign after quitting,
  choose **Load Game** in the main menu and pick the automatic save. Winning
  the last mission unlocks the bonus campaign in the main menu.
- **Not yet:** multiplayer saves, and loading the original game's own saves
  (they show in the list greyed out, with a note).
- **Deleting.** Select a save and press Delete; you're asked first.
- **Original and Enhanced.** A game saved in one mode loads in the other. A snapshot restores the saved state
  directly; a log-only save replays under its saved mode. The game then goes
  on in your current mode.

## Controls

OpenBFME reads the key bindings from **your install's own CommandMap.ini**, so
the keys are the original game's. In particular:

| Keys | What they do | Compared with the original |
|---|---|---|
| Right click | give an order (move, attack, ...) | same: the original's default |
| Right drag while placing a building | scroll the map; the placement stays | same |
| *Alternate mouse setup* option | left click orders instead | same setting (`AlternateMouseSetup` in `Options.ini`); `-- --classic-mouse` forces it for one run |
| Ctrl+1 ... 9 | make a control group; its number stands beside the selected units of the group | same |
| 1 ... 9 | select the group; press twice quickly to look at it | same (the double press is the original's 5 game frames) |
| Shift+1 ... 9 | add the group to the selection | same |
| Ctrl+F1 ... F8, then F1 ... F8 | store a camera position, jump back to it | same |
| Command bar letters | the underlined letter of a button presses it (A is Attack Move) | same |
| Ctrl held + click | force-attack a unit, building or the ground (also your own) | **OpenBFME only**: 2.01 has no force-attack, see [below](#force-attack) |
| S | stop | same |
| D / F / G | stances | same |
| Space | jump to the last radar event | same key; it jumps to where the announcer's last message happened (an attack on your units or buildings, for example), a mission script's radar ping or one of your [pings](#ping-wheel). Pressed again within 2 seconds it goes to the one before; after a minute they are forgotten |
| \` | open the spell book (powers) | same |
| F12 | screenshot | same |
| Esc | the game menu (Resume, Options, Restart; LAN: Forfeit, Exit) | same |
| Enter | LAN / online: chat to everyone (Enter sends, Esc cancels and keeps what you typed) | same |
| Backspace | LAN / online: chat to your allies | same |
| Ctrl+B, then click the ground | LAN / online: place a beacon (up to 3) your allies see on the map and minimap | same |
| Delete | with your beacon selected: remove it | same (Delete is Sell) |
| Shift+Up / Shift+Down | nothing | same: 2.01 has no action for them |
| Ctrl+Z | free camera on / off | **OpenBFME only** (no original key uses Ctrl+Z) |
| F11 | frame rate counter on / off | **OpenBFME only** (no original key uses F11) |
| Alt+Enter | window / full screen | **OpenBFME only** (no original key uses Alt+Enter) |
| G held | the [ping wheel](#ping-wheel) | **OpenBFME only**; a quick tap of G is still the original G (Hold Ground, or a button's hotkey); the key can be changed in Options |

On a German keyboard layout, Y and Z swap as in the original.

### Ping wheel

The ping wheel is an OpenBFME addition, a quick way to mark a spot on the map,
as in many newer strategy and team games. It works in skirmish games for now.

1. Point at a spot on the map (or on the minimap) and hold **G**.
2. A wheel opens under the pointer. Move the pointer towards a sector:
   **Attack here** (up), **Reinforcements** (right), **Danger, fall back**
   (down) or **Need help** (left). The middle is **Look here**.
3. Let go of G. The ping appears on the ground and on the minimap, with a
   sound. Space jumps the camera to the last ping, as it does for the
   game's own radar events.

G is also the original game's key for Hold Ground and for some buttons. A
quick tap of G still does that; only holding it opens the wheel. The original
action then happens when you let go of G rather than when you press it.

A left click also places the selected ping; a right click or Esc closes the
wheel without one. You can place three pings every five seconds. The pings
use the game's own beacon model, minimap ping and beacon sound, read from
your install.

In Options, on the Interface tab, you can turn the wheel off or move it to
Alt+G or J (keys the original game never uses) or one of the mouse's side
buttons. If a mod binds Alt+G or J itself, the mod keeps it and the wheel
stays off.

Pings are only shown on your own screen for now. They are not yet sent to the
other players in a network game, so the wheel is off there.

### Chat and beacons

In a LAN or online game, **Enter** opens the chat to everyone and **Backspace** the chat to your allies, as in the original
(observers' Enter goes to the other observers). Lines show at the top right as `[Name] <Team> text` in the sender's colour and
fade after about 20 seconds; while the chat window is open the last lines stay on screen (an OpenBFME addition). Allies-only
lines are only ever sent to your allies' computers. Type `/mute Name` to hide a player's lines on your screen, `/unmute Name`
to show them again and `/mute` to list who you muted (OpenBFME: the original has no mute you can reach in a multiplayer
game). To report a player for what they wrote, use **Report** on the score screen or the online menu.

**Ctrl+B** and a click on the ground place a beacon: your allies and observers get "A Beacon was placed by ..." with a
minimap ping, your enemies never see it. You can have three; select one and press Delete to remove it.

### Force-attack

Force-attack with Ctrl is an OpenBFME addition. It comes from Command &
Conquer Generals: Zero Hour, the engine BFME was built on. RotWK 2.01 still
carries the key's name and the attack's code, but nothing in the program ever
switches the mode on (this was checked in the program itself, stop S-1675).

What Ctrl does today: in OpenBFME, holding Ctrl while you click force-attacks.
The original differs: there, holding Ctrl while you press the left button
starts a selection made from the points the pointer passes, instead of the
usual box (stop S-4360). OpenBFME does not have that selection yet, and
whether it keeps Ctrl for force-attack is still to be decided.

The attack it gives is RotWK's own code: Ctrl+click on the ground makes the
selected units fire at that spot until you give another order; Ctrl+click on
a unit or building attacks it, your own included.

Whether your own units and buildings can be attacked is decided by the weapon,
as in the original: a unit only fires at your own side with a weapon that can
hurt it. Arrows and a trebuchet's rocks never hurt your own side, so archers
and trebuchets ordered onto your own building don't fire.

Alt sends the original's order-mode message, but no order reacts to it yet.

## Online play (test feature)

Online play is a **test feature**. The game has a default lobby configured;
you do not need to supply one to open Online. A working lobby, relay and
platform service are needed for their respective features; this guide does
not establish live service availability.

How it works: a **lobby** holds the game list and builds the game's start; a
**relay** passes every turn between the players, so nobody sees anyone
else's address and no router needs a port opened. The relay keeps a log of
the game's orders, from which a replay of the game can be made.

**From the main menu.** Choose **Online**. The game opens RotWK's own online
screens, connected to the OpenBFME lobby instead of the old GameSpy service:

1. **Sign in.** Type a name in the **Nickname** box and press **Log In**. The
   lobby signs you in with your installation's identity under that name;
   the e-mail and password boxes are not used. The game remembers the name
   for next time. The launcher also offers account linking and recovery.
2. **Home** shows the lobby's message of the day, or says that the lobby has
   none.
3. **Open Play** is the server browser: the list of open games (name, map,
   players; a lock means the game has a password). Click a column header to
   sort, **Refresh** to fetch the list again, **Join Game** to join the
   selected game, or **Create Game** to host one (a name and, if you want, a
   password).
4. The **staging room** is the same screen as a LAN game's: the slots,
   factions, colours, teams, the map and the rules, chat and **Ready**. The
   host presses **Play Game** once everyone is ready.
5. If the lobby has no relay yet, it refuses the start and the game says
   "Online games can't start yet: no relay server is available." With a
   relay, the game loads and plays through it.

**BFME1** has its own screens for the same steps: **Multiplayer**, then **Online**;
Open Play is called **Custom Match**. Its rooms have no **Ready** box (having the
map is enough), and the host removes a player by choosing Open, Closed or a
computer player in that slot. See [BFME1.md](BFME1.md#multiplayer).

**If your game closed during a match** (a crash, a lost connection), start
OpenBFME again on the same installation identity, choose **Online** and log in.
A matching nickname alone does not recover another installation's slot. The game
asks whether to rejoin your running game; you can also pick it in Open Play,
where it is listed with **REJOIN**, and press **Join Game**. The game then
catches up with the match (a line on screen shows the progress) and puts you
back in it. Other running games are listed with **WATCH**: Join Game on them
lets you watch as a spectator.

Joining a match that has already started as a new player ("hot join") is
not possible.

**TOURNAMENT** offers Quick Match (1 vs 1 or 2 vs 2) and tournaments;
**STATS** reads platform statistics. Friends and chat use the game's
Messenger. These require the corresponding online services. Strategic
(War of the Ring online) is still unavailable.

**Which lobby.** Release builds use `https://play.openbfme.com`. To use
another one, start the game with `--online-lobby=<the lobby's address>`, or
set the `OPENBFME_LOBBY` environment variable, or put
`OpenBFMEOnlineLobby = <the lobby's address>` in Options.ini.

**Joining a game.** The host gives you a link such as
`openbfme://join/0123456789abcdef` (or a web page that shows it). Once the
launcher handles these links, clicking the link starts OpenBFME in that game.
To make the launcher handle them, use the following **Linux shell** command
from the unpacked package, with `OPENBFME_LOBBY` set to the intended lobby's
base URL. On **Windows**, use `OpenBFMELauncher.exe` and replace the quoted
shell variable with that URL in quotes:

```sh
./OpenBFMELauncher.x86_64 --headless -- --register-url-handler --lobby="$OPENBFME_LOBBY"
```

On Windows this adds an entry for your user only (no administrator rights).
On Linux and the Steam Deck it adds a hidden `openbfme-url.desktop` entry in
`~/.local/share/applications`.

**A menu entry on Linux.** The game and the launcher show the OpenBFME icon
(the ring) in their windows and task bars. On Linux and the Steam Deck you can
also add an "OpenBFME" entry with that icon to your desktop's menu. From the
unpacked Linux package, with a desktop environment installed:

```sh
./OpenBFMELauncher.x86_64 --headless -- --install-desktop-entry
```

It writes `~/.local/share/applications/openbfme.desktop` (starting this
launcher) and the icon `~/.local/share/icons/hicolor/256x256/apps/openbfme.png`.
On Windows the icon is in the `.exe` files themselves.

The remaining examples use a **Linux shell**, the unpacked game and
`OPENBFME_LOBBY` set to the test lobby's base URL. On **Windows**, use
`OpenBFME.exe` instead of `./OpenBFME.x86_64` and substitute that URL in quotes.
All players need accessible, verified game installations. You can also start
the game straight from a terminal:

```sh
./OpenBFME.x86_64 -- --online-lobby="$OPENBFME_LOBBY" --online-join=0123456789abcdef --online-name=Player
```

The game signs you in under that name with your installation identity, joins,
says you are ready and waits for the host to start. Everyone needs compatible
engine, rules and mounted-data identities; mismatches are refused by name.
Joining a room of the other mode (Original or Enhanced) through the menu asks to switch
for that game without changing the saved Options.ini setting.

**Hosting a game** (for testers):

```sh
./OpenBFME.x86_64 -- --online-lobby="$OPENBFME_LOBBY" --online-host --map="maps/map mp fords of isen ii/map mp fords of isen ii.map" --online-slots="player:-1:0:0;open" --online-players=2
```

The log shows `GAME ONLINE hosting game <id>: invite openbfme://join/<id>`.
Send that link to the other players. The game starts once they are in and
ready. In `--online-slots`, each slot is `state:faction:start:team`, where
state is `player` (you), `open` (for someone joining), `closed`, or an AI
level (`easy`, `medium`, `hard`, `brutal`). The faction is a number, and -1
means random.

The session log (see [Logs](#logs)) has `GAME ONLINE` lines for each step,
and the reason when the lobby refuses something.

**When someone loses their connection** (also a test feature). The others
see the usual disconnect screen with each player's timer. If the timer runs
out, the player is not removed at once as on a LAN: their army stays theirs
and stands still for five minutes, so they can come back. If they don't, their
army goes to an ally, as on a LAN. Pressing **Kick** on the disconnect screen
(all the other players) hands the army over at once.

**Rejoining after a crash or a lost connection.** Start the game again on the
same computer with:

```sh
./OpenBFME.x86_64 -- --online-lobby="$OPENBFME_LOBBY" --online-rejoin
```

The game signs in as the same player (it keeps the lobby session in its user
data), asks the lobby for your running game and gets a new pass for it. The
screen shows "Rejoining the game: catching up" while the game replays
everything that happened since the start at full speed, then you are back.
The other players wait a moment at the end of it. Catching up grows with the
game's length: on a fast PC about 10 seconds for a ten-minute game, a minute
for half an hour, two minutes for an hour. If you are in more than one
running game, add its id: `--online-rejoin=<game id>`.

**Pausing a network game.** Press **Pause** (the Pause/Break key). The game
stops for every player at the same moment, and the screen says who paused
it. Any player presses Pause again to resume. The original game cannot pause
a multiplayer game at all; this is an OpenBFME addition.

**Watching an online game as a spectator.** If you are not one of its players,
you can watch a public game with its id. Private rooms refuse spectators:

```sh
./OpenBFME.x86_64 -- --online-lobby="$OPENBFME_LOBBY" --online-spectate=0123456789abcdef
```

If the game has not started, the game waits for the host to start it; you
can also join a game that is already running (the game first replays what
happened, at full speed). You see the whole map with no fog of war and every
player's army. Press **0** for everyone's view, **1**–**8** to select an occupied
lobby slot, and **T** to toggle allied vision. The caster HUD shows the selected
player's resources, command points and power. The host can set a spectator
delay in the lobby (in seconds; 120 by default): you watch that far behind the players,
so you cannot tell them what the other side is doing. A spectator never
slows the players down.

## Known issues

These are the open gaps a player is most likely to notice. Each one is a
recorded stop in [STOPS.md](STOPS.md); the ID is given for reference.

**Not available yet**
- Heroes carry over from one campaign mission to the next with their
  experience, but the campaign's saves are OpenBFME's own, not the original
  game's: a campaign saved in the original game cannot be continued (S-1360).
- War of the Ring can be played alone or over LAN, and saved and resumed,
  but not online yet (S-4075). A battle with more armies than its map has
  start positions is decided automatically instead of being fought (S-1342).
- Online play is a test feature; Quick Match, tournaments, statistics and
  friends have service-backed implementations, but War of the Ring online
  is not available (see [Online play](#online-play-test-feature)).
- A language the All In One BFME Launcher service does not list is accepted,
  but its language archives are not checked: the game shows a warning when it
  starts (once per install, with *Copy details*; S-1561).
  OpenBFME's own texts (the online screens, the rules tab) are English only.
  Players whose games are in different languages may not be able to join
  each other's games or play each other's replays.

**Looks or sounds different**
- Team colours on units and buildings use the original's blend, but which
  colour a map without one gets is an educated guess (S-119).
- The computer opponent builds, attacks and finishes games, and uses its
  heroes, spell book and powers, but it does not yet defend its base the way
  the original does, it expands to a second base with only some factions, and
  it skips some powers (S-417, S-1421).
- Units, buildings and trees cast shadows, but they are not yet drawn exactly
  like the original's, and a building's placement preview casts no model
  shadow (S-3304). Placement previews can draw authored decal shadows,
  including area-of-effect decals.
- Buildings in the fog are drawn as you last saw them, but a loaded game
  remembers them as they are at that moment (S-561).
- Some sounds are missing: units being damaged, scripted music and parts of
  the big-battle ambience (S-1242, S-246, S-248).
- Movies have no subtitles (S-1710).
- Menus are laid out for 1024x768 and scaled; at other window sizes text and
  click targets can be slightly off (S-130, S-455).

**Menus**
- Menus work with the keyboard (arrows, Enter, Esc and PageUp/PageDown) and
  a game controller (D-pad/left stick, A/B and shoulder buttons), but a
  controller cannot give orders during a game.
- The graphics detail settings set the particle limit, texture quality,
  terrain, shader detail, shadows and health bars, but the model, animation
  and water detail rows are greyed out (S-3402). A texture quality, terrain
  or shader detail change shows from the next game.
- Replays can be watched from *Load Replay*, with caster playback controls
  (pause, speed and seeking). After a LAN or online game the score screen's
  *Save Replay* keeps the last replay under a name of its own. The score
  screen's graphs are simplified (S-1063).
- Online: when a player's game crashes, the others drop that player when the
  disconnect screen's bar runs out, but only if the game's first player still
  in it (the packet router) runs this version or later: everyone in an online
  game must update, or a crash can still freeze it (S-4810).
- Online and LAN: a player still loading the map about a minute after the
  others finished is treated as gone and dropped when the disconnect screen's
  bar runs out (S-4811).

**In-game interface**
- Radar: the stealth alerts are missing (S-2452).
- Hero bar: a Create-a-Hero hero shows its class's icon, not its own picture
  (S-2521).
- Help boxes and tool tips: a hero's help does not count battles fought, the
  main menu's My Heroes and Quit buttons show no tool tip, and the lobby, the
  Create-a-Hero builder's power tips, the disband and rename tips, the control
  bar's resource, command point and menu buttons and the War of the Ring map
  have no tool tips yet (S-4612, S-4610). Help box text wrapping is an
  educated guess (S-2702).
- Build bubbles don't flash yet; queued-unit counts are drawn (S-2701).
- Selection rings always use the highest-detail look, whatever the detail
  setting (S-2522).

There are many more, smaller stops; the README gives the current count.

## Troubleshooting

**The game can't find my install, or refuses it.** Make sure both games are
installed and patched (RotWK 2.01, BFME2 1.06), both in the same language. Choose the
folders by hand with *Browse...*: the RotWK folder holds RotWK's archives,
the BFME2 folder BFME2's. The screen says what is wrong with a folder: which
file differs and what to do. A RotWK folder that mixes the two 2.01 layouts
(for example `INI.big` patched by EA's patch but `Maps.big` not, or EA's patch
applied and the All In One `_patch201*.big` files copied in as well) is
refused: patch a clean disc install with EA's official 2.01 patch only, or let
the launcher download the games. If the screen says your `Data1.big` holds a
version OpenBFME does not know and your install is unmodified, please report
the message on GitHub so that version can be added. To pick again later,
delete `install-paths.cfg` in the game data folder.

**A movie doesn't play.** If your install lacks a movie file (some copies
have the logo movies removed), the game skips that movie, as the original
does, and the log has a `MOVIE ERROR` line naming the file and the folders
searched (`Lang\<language>\Data\Movies`, then `Data\Movies`). If a movie
starts but can't be decoded, the game shows "The movie ... could not be
played" with the reason for a few seconds, then carries on. Either way,
send us the log.

**The game crashed.** Start it again: it tells you which log belongs to the
crashed run and offers **Open log folder**. Send that log (see below). Crash
logs contain a backtrace that tells us where it happened.

**An error message, then the game closes.** That is a problem the game
cannot continue from (OpenBFME stops rather than guessing). The message
names the error and the log; please send both.

**The launcher doesn't start after an update.** It keeps the previous
version as `OpenBFMELauncher.old` (Windows: `OpenBFMELauncher.exe.old`) until
the new one has started once. Rename that file back to the launcher's name.
This is the Windows/Linux updater; Mac preview packages are updated manually.

**The launcher can't update.** It shows why (offline, GitHub's hourly
limit, a failed check). Play still starts the newest installed version.
Keep the launcher in a folder you can write to.

**The game says "Updates skipped" or "Update not installed".** The line in
the corner of the menu names the reason (offline, GitHub's hourly limit, a
download that failed its check). The game you have still starts; the check
runs again at your next start, and an interrupted download resumes. Open the
launcher for the details: it shows the last failure and has **Open log
folder**.

**The game still shows the old version after an update.** An update is used
from the next start: close the game and start it again. If you unpacked a
new download next to an old one, start the game from either folder: both
start the newest installed version.

**Which file do I download?** One file per system:
`openbfme-<version>-windows-x64.zip`, `openbfme-<version>-linux-x64.tar.gz` or
`openbfme-<version>-macos-arm64.zip`.
The `openbfme-launcher-...` files are update files for launchers from before
this layout; you don't need them.

## Reporting a bug

- Open an issue on
  [GitHub](https://github.com/Open-BFME/openbfme-godot/issues), or post in the
  OpenBFME Discord's `#feedback` channel (join from the
  [YouTube channel](https://www.youtube.com/@OpenBFMEGodot) page).
- **Attach the session log** of that run (see [Logs](#logs)). For launcher
  problems, attach `launcher.log` from the launcher data folder.
- Say which version you played (top right corner of the menus, and the first
  line of the log) and what you did when it happened.
- Tell us what looks, sounds or plays differently from the original game:
  that is the most useful feedback of all.
