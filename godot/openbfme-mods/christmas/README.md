# Middle-earth Christmas

One local switch controls the winter menu and carols, falling snow, snow-covered ground, sleigh flybys and festive models. There are no new commands, units or powers. The manifest declares RotWK and the experimental BFME II edition. BFME I is excluded.

## Get the models

Open **Mods** in the OpenBFME launcher and press **Download the models**. The launcher downloads a patch of about 23 MB, builds the
models from your own Rise of the Witch-king 2.01 and Battle for Middle-earth II 1.06 folders and turns Christmas mode on. Start the
game once first, so the launcher knows those folders. Nothing in the game folders changes.

The patch holds only what the mod adds: new shapes, textures, names and lists of positions. Everything the game already has is read
from your copy. The launcher accepts exactly the patch named in `launcher/scripts/core/christmas_patch.gd` by size and SHA-256, and
checks every model it reads and every file it writes. An error or a cancelled download leaves an installed pack as it was.
`OpenBFMELauncher -- --openbfme-mod-get=christmas` does the same without a window.

### Publish a new patch

1. Build the pack as described below, look at it in the game, then run
   `python3 tools/christmas_w3d/make_patch.py --pack PACK --out christmas-rotwk.obpatch`. It needs Python 3.14 for Zstandard.
2. Put the printed size and SHA-256 and a new tag (`christmas-mod-<n>`) in `christmas_patch.gd`.
3. Attach the file to a GitHub pre-release with that tag, never to a game release. Published patches stay: older launchers use them.

## Build the models yourself

For Rise of the Witch-king 2.01, set `ROTWK_INSTALL` and `BFME2_INSTALL` to your game folders. Run this from the repository root.

```sh
python3 tools/christmas_w3d/build_christmas_pack.py
```

For standalone Battle for Middle-earth II 1.06, set only `BFME2_INSTALL` and run the following command.

```sh
python3 tools/christmas_w3d/build_christmas_pack.py --bfme2-only
```

You can pass the folders with `--rotwk` and `--bfme2` instead. The game uses a single pack folder per profile.
Rebuild for the edition you want to play when you switch editions. **Keep the generated pack private.** It contains data from your games. Only the patch may be shared.

The default folder is `user://openbfme-mod-packs/christmas` in OpenBFME's Godot user data. On Linux this is
`$XDG_DATA_HOME/godot/app_userdata/OpenBFME/openbfme-mod-packs/christmas`, with `~/.local/share` as the default data home.
Windows and macOS use the Godot app data folder under `%APPDATA%` and `~/Library/Application Support`.
For a custom profile, pass the full path to that profile's `openbfme-mod-packs/christmas` with `--out`.

The builder checks the game archives, builds beside the destination and replaces the previous pack only on success.
It accepts a new or empty folder, or a pack identified by `openbfme-christmas.txt`. The older `--clean` flag has the same safeguards.
If your system cannot exchange folders atomically, or if you have an older pack without this file, move the previous folder
aside before building. Use a separate output folder for `--only` previews. The game rejects partial builds.

At startup, the game moves a previous `user://asset-packs/MiddleEarthChristmas` pack only if it recognizes the builder's
README and the new folder is absent. An unrelated folder with that name stays where it is. The old name is reserved
and never appears as a second switch. Move an unmarked migrated pack aside and build a fresh one.

## Turn it on or off

- In the launcher, open **Mods → OpenBFME mods → Middle-earth Christmas**. The card shows the local model count or any problems.
- In the game, open **Options → Graphics → Christmas mode** and accept. **Restart the game** for the whole change to take effect. Everything in your current session stays as it was. Very Low and Low weather detail turn off falling snow.
- Both controls share the `christmas` line in `user://openbfme-mods/enabled.txt`. An empty file means off. Only installations without this file can inherit an old `OpenBFMEChristmasMod = yes` in `Options.ini`.
- For one run, use `godot --path godot -- --christmas` or `--openbfme-mod=christmas`. These add to the saved choices. `--no-openbfme-mods` suppresses all presentation mods for the run.

Without a model folder, you can try the menu, music, weather and sleigh on their own. The game tells you how to get the models.
If a folder exists, the game checks the edition, completion flag, file names and sizes before loading Christmas.
Download the models again, or rebuild them, when a pack is incomplete, outdated or for the wrong edition. The game names incompatible model skeletons at startup.

## Multiplayer and input

Players on the same simulation profile can use different cosmetic packs. The network profile records pack details for diagnostics and excludes them from the compatibility digest. The renderer reads the replacements. The simulation reads launch bones and wall meshes from the game archives. Christmas uses separate random generators and a render-time clock. It reads terrain height, adjusts a copy of the terrain texture and draws snow and a sleigh. It sends no orders or network messages.

Picking tests the drawn model. A larger hat or tree can change which object a click selects. Players still send normal synchronized orders. The same mouse coordinates need not produce the same order on two clients. Presentation scripts are trusted code and have access to the host.

## Verification

Run `godot --headless --path godot --script res://tests/christmas_mod_test.gd` and `res://tests/openbfme_mod_packs_test.gd` with the same command for the host and file-backed tests. The exported mod needs only its five scripts, manifest and sleigh. The Blender generators and original model inputs for the local builder live in `tools/christmas_w3d/art`. The sleigh keeps its embedded textures and loads directly from the GLB.

The manual RotWK test starts the actual game with a seed, records frames 1 through 3000 and fails on missing frames or a mismatched pack. The solo scenario issues fixed attack orders to archers, infantry and Rohirrim. Use separate clean data directories, one with the locally built pack. The following Bash commands use the existing per-frame hash option without the automatic ping-wheel driver.

```bash
set -e
scratch=$(mktemp -d)
XDG_DATA_HOME="$scratch/winter" python3 tools/christmas_w3d/build_christmas_pack.py --clean
test_script=res://tests/christmas_lockstep_test.gd
args=(--seed=1225 --check --no-record --pingwheel=hash)
evendim='--map=maps/map mp evendim/map mp evendim.map'
for side in winter plain
do
    mod=()
    if [[ "$side" == winter ]]
    then
        mod=(--christmas)
    fi
    XDG_DATA_HOME="$scratch/$side" OPENBFME_CHRISTMAS_TRACE="$scratch/$side.txt" \
        godot --headless --path godot --script "$test_script" -- \
        "${args[@]}" "$evendim" "${mod[@]}"
done
cmp "$scratch/winter.txt" "$scratch/plain.txt"
```

For a mixed loopback game, keep those variables and start two independent processes. The network test uses ordinary scripted player inputs and two AIs. It samples archer and cavalry health on held logic frames and requires damage to both. Each peer also checks received CRCs and drains ten further frames before disconnecting.

```bash
net=("${args[@]}" --net-script --net-crc=1 '--map=maps/map mp fall back 4p/map mp fall back 4p.map')
slots='human:FactionMen:0:0;human:FactionMordor:1:1;brutal:FactionMen:2:0;brutal:FactionElves:3:1'
XDG_DATA_HOME="$scratch/winter" OPENBFME_CHRISTMAS_TRACE="$scratch/host.txt" \
    godot --headless --path godot --script "$test_script" -- "${net[@]}" --christmas \
    --net-host=34716 --net-name=Winter "--net-slots=$slots" &
host=$!
sleep 2
XDG_DATA_HOME="$scratch/plain" OPENBFME_CHRISTMAS_TRACE="$scratch/join.txt" \
    godot --headless --path godot --script "$test_script" -- "${net[@]}" \
    --net-join=127.0.0.1:34716 --net-name=Summer
wait "$host"
cmp "$scratch/host.txt" "$scratch/join.txt"
```
