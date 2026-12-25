# Inspect the unit pack

Use a local installation, the built Godot project with its matching GDExtension,
Python 3 and Pillow. The renderer needs a display and DejaVu Sans. The checker
also works headlessly. Supply the Godot executable on PATH or pass
`--godot /path/to/godot`. Run from the repository root with `ROTWK_INSTALL`
and `BFME2_INSTALL` pointing at your own installations. Keep the generated pack,
images, inventory, reports and logs private in the ignored workspace.

```sh
T=tools/christmas_w3d
U="$PWD/workspace/christmas/units"
python3 "$T/build_christmas_pack.py" --out "$U/pack" --report-json "$U/fits.json"
python3 "$T/unit_sheets.py" --check
python3 "$T/unit_sheets.py" --out "$U/pilot" --only '^(musauron|gumaarms)_skn ' --retail
python3 "$T/unit_sheets.py" --out "$U/closeups" --pack-only --strict
python3 "$T/unit_sheets.py" --out "$U/variants" --pack-only --variants --only '^[a-z0-9_]+-' --strict
python3 "$T/unit_sheets.py" --out "$U/detail" --pack-only --lod --only '_skn[ml] ' --strict
python3 "$T/unit_sheets.py" --out "$U/retail-gaps" --retail
python3 "$T/unit_costs.py" --pack "$U/pack" --inventory "$U/closeups/inventory.json" --out "$U/costs.csv"
```

Use a fresh output folder for each selection so previous sheets stay separate.
The default pack is `$U/pack`. Pass `--pack` to use a different one. For a
standalone BFME2 run, build a separate pack with
`--bfme2-only --bfme2 "$BFME2_INSTALL"`. Set `OPENBFME_EDITION=bfme2` for
the sheet tool and cost report, and use that edition's own inventory.

## Reading a run

* `inventory.json` records unit templates, inherited draws, animation and model
  conditions, named upgrades, weapon sets and horde compositions. The scanner
  follows included files and omits obsolete, demo-test and cinematic folders.
  It reads declarations without executing Lua or evaluating a match.
* `job.json` lists requested W3Ds, aliases, selected template, subobjects, clip
  candidates and omitted references. A shared skin has one representative
  draw per sample. A model count can include equipment, corpses and alternate
  appearances. It is different from a template count or a count of heroes.
* `render.json` records pack compatibility, actual clip names, frame numbers,
  hidden meshes, missing motions and errors. A bad pack fails the command.
  `--strict` also fails on a render error after writing the available sheets.
  An unavailable animation leaves a gap. If idle is missing the first column
  is labelled as a bind pose.
* `sheets/index-*.jpg` groups the samples by faction. Open the labelled sheet
  for a single W3D to see all three views for every frame. The Godot tool
  loads W3DInstancer with the pack and samples idle, then 13%, 47% and 81% of
  walk, attack and death. `--retail` adds a matching idle strip and saves a
  second full PNG for every W3D using the unmodified installation.
* `--only` matches the model key followed by a space and the template aliases.
  Use `--only '^guboromir_skn ' --attack-clip HRNB` for the horn. To inspect
  a flying rider, use `--only '^(cufellbst|muwchkngfb)_skn ' --hide '^(WINGS|FELL_BEAST)$'`.
  These options affect the inspection only. Recheck unhidden views too.
* `--frame '^XM_HAT' --margin 2.6` keeps the surrounding model visible while
  centring each angle on the animated cap. With `--retail`, the same cap
  coordinates frame the original head. `--frame SHIELD --tilt -75` checks the
  underside of a fallen shield. Name a mesh visible throughout the clip.
* `--variants` samples the declared weapon toggles and the combined named
  upgrade subobjects. The selected Create-a-Hero equipment is in the job.
  These are samples. Verify profile combinations, Lua-triggered switches,
  material-only armour changes, particles and camera readability in a match.
* Each CSV row compares the original and packed first HLOD of one horde member
  at one detail level. It counts named drawable layers including upgrades,
  mounts and headgear. Mutually exclusive skins are separate alternatives.
  The horde totals multiply by the initial payload. The numbers exclude
  particles, spawned banners, reinforcements and additional draw calls.

## Changing the fit

Use the longest matching stem prefix in `unit_fit_overrides.json`. With the same
skeleton, medium and low models reuse the detailed brow and pivot list and
generate cheaper caps. A fixed local seat is for a rigid body with no separate
head. Supply one named mesh and local pose per pivot, then check the sheet.

`unit_art.py` builds the caps, open wreaths and shared atlas. `unit_smith.py`
generates replacement geometry in the original grip frame. `unit_gear.py`
assigns inlays to existing faces and preserves the joints and topology of
flexible pieces. Inspect both the grip and the rear face. Confirm that the
retail effects and visibility changes survive. Run
`python3 -m pytest -q tools/christmas_w3d/test_unit_fit.py` for the synthetic
tests. They need no game files.
