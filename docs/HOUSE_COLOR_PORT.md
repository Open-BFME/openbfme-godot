# Player house-colour rendering

Ordinary player colours now use the same per-texel recolouring path as custom
heroes. Live animated models, static draw modules and map previews cache model
variants by palette. House textures stored as
compiled JPEG plus PNG alpha are decoded through the existing packed-image
loader; ordinary model texture lookup precedence is unchanged. Changing a drawable's owner
colour switches its variant; a custom hero palette keeps precedence. The
`house_colors` option still disables this presentation feature.

Donor evidence from Open-BFME-2:

- `W3DModelDrawRva000B8FA1.cpp`, BFME2 VA 0x4B8FA1: read the controlling
  player's colour and pass kind 1, that colour and two zero colours to the
  render object's house-colour setter.
- `MeshClassRecolorPrototype.cpp`, BFME2 VA 0x54B8C0: a mesh part whose name
  begins with HOUSECOLOR, case-insensitive, receives primary-colour ambient
  and diffuse materials. The part is the text after the first dot, or the
  whole name when there is no dot. Our channel unpacking uses the existing
  target ARGB convention rather than the donor's address-derived ABI casts.
- `WW3D2/bfme2_mesh_material_pass.cpp` (MeshClass::RecolorHouseColor; an attempt then), BFME2 VA 0x54C470: recoloured textures
  are identified by texture and palette, and classic meshes use a second
  texture stage. This is an attempted reconstruction, not additional proof
  of every effect permutation.
- `ShaderClassApply.cpp:1425-1436` maps the house-colour detail operation (13) to
  texture-alpha blending. `MeshMatDescFXShaderConversion.cpp` maps detail mode 13 to
  HouseColorEnable. The RotWK effect path is recovered from `defaultw3d.fxo` (below).

The shared recolour routine was already ported from RotWK 0x531C77 (BFME2
0x5321A7): kind 1 multiplies the house texture's red byte by each colour
channel, shifts each product right by eight, and retains alpha. Kinds 2 and 3
also accumulate the green/blue channel contributions, with saturation. Baking
runs before texture filtering, using the existing mipmap behavior. Ordinary
player colours previously multiplied the base texture by the team colour under
the house texture's alpha, ignoring its RGB shading.

## Whose colour, and on what (read in BFME2 1.06's game.dat)

- **The player's colour.** `Player::init` (BFME2 0x6AF729) stores the
  PlayerTemplate's `PreferredColor` as day and night colour, whatever the faction
  (Civilian, Neutral and Observer are 64 64 64), and 0xFF404040 for a player
  without a template (0x6AFB8A). The map's `playerColor` replaces both,
  `playerNightColor` then the night one (0x6A9ACC). `Player::getIndicatorColor`
  answers it; the stored fields, which the state hash covers, are unchanged.
- **The object's colour.** `Object::getIndicatorColor` (0x68B026, by night
  0x68B050) is its player's, or black without one. `Drawable::setIndicatorColor`
  (0x6741DE) takes it when the drawable is bound and again when the object changes
  its team (`Drawable::changedTeam` 0x6742AC, called at 0x697506): a captured
  building shows its new owner. Here that is the client event `OWNER_COLOR`.
- **The draw module.** `W3DModelDraw::replaceIndicatorColor` (0x4B51DA) returns
  when the module's `OkToChangeModelColor` is not set, and tints nothing for a black
  colour. The base game leaves it unset or `No` for example on the neutral `Inn` and
  `Outpost` and on many `CINE_` units. W3DFloorDraw and W3DPropDraw have no such
  function. A Create-a-Hero's colour set does not ask for the field (0x4B901D).
- **The switch.** `ENABLE_HOUSE_COLOR` (0x7BD2A6 -> 0x63D68E) hides and shows the
  colours of all objects; switching off skips `BASE_SITE`, and a drawable coloured
  while it is off shows only `BASE_SITE` and `ALWAYS_SHOW_HOUSE_COLOR` (0x6741DE).
  25 of the 26 mission maps of both games (`map good`, `map evil`, `map ang`; not
  `map ang gundabad`) carry it, always switching off, so those missions show no
  team colours. The switch is not part of a saved game
  (`GameLogic::xfer` 0x63B509): every start and load sets it from GameData
  `EnableHouseColor` again (0x641250, called at 0x6485E0), so a loaded mission
  shows them, in the original as here.

RotWK's game.dat was not read for this section; S-119 says what that leaves open.

## The combine (recovered from RotWK's game.dat and defaultw3d.fxo)

The recoloured texture's alpha is the team region (the retail `HC_*.tga` files
carry a near-binary region mask in alpha and the shading to tint in red; the
recolour keeps alpha, RW 0x531C77). Retail mixes the recoloured texel in after
the diffuse light, so the team colour region is not lit (it does not darken in
shade). Which formula runs depends on how retail draws the surface:

- **Converted to DefaultW3D.fx** (the surface is single-pass, single-material,
  with a supported blend, no DetailAlpha and a supported mapper:
  `w3dfxconvert.h`; at the High and UltraHigh static levels, whose gamelod.ini
  sets ShaderMaterialReplacement; technique `Default`, `PS_Array`): the effect
  sets `HouseColorEnable`, `Texture_1` becomes the recoloured copy of `Texture_0`
  and the pixel shader index adds 144 (`NumTextures` 1 becomes 2,
  `SecondaryTextureBlendMode` becomes 3; the mesh's own second texture is
  dropped). The shader (`PS_Array[155]` and its shadow / shroud / fog variants)
  computes `2 * (lerp(t0 * diffuse light, hc * 0.5, hc.a) + specular * alpha) * cloud`.
- **Fixed function** (every other single-texture mesh; with several passes or a
  stage 0 texture array it takes no colour, BFME2 0x54CB2E, S-6022): the recoloured texture
  replaces stage 1 and DetailColor becomes 13: BLENDTEXTUREALPHA of it over the
  diffuse-lit base, `lerp(2 * t0 * diffuse, hc, hc.a)`, alpha unchanged. The
  specular is not part of the term the region replaces: with the shader's secondary
  gradient set (`D3DRS_SPECULARENABLE`, RW 0x537AE5) it is added after the blend
  twice, `cur.a * spec` by stage 2 (`MODULATEALPHA_ADDCOLOR(CURRENT, SPECULAR)`,
  RW 0x53764F-0x5376A4, applied when the device has more than 2 stages, RW
  0x537973) and `spec` by the specular add; without the secondary gradient there is
  none (S-6023).

The two agree where the surface has no specular: the converted shader's
`hc * 0.5 * 2` is `hc`. Ordinary player colours (kind 1) and heroes' colour sets
(kind 3) use the baked texture; the map builder's per-instance colour recolours
the filtered texel as kind 1 (`(R * colour) >> 8`), which is an approximation
(retail recolours before filtering). Facts are pinned in
`tools/render/test_house_color_binary_facts.py`. The cloud factor is not applied
(S-390).

Remaining limits are explicit under S-119 / S-022: RotWK's own copies of the rules
above, whether the unmatched Grid-family mapper class
changes a surface's class (S-6020), and the options' ShaderLOD not reaching the
renderer (S-3402). This is not a claim of pixel-identical retail rendering.

Validation includes `test_cah2.cpp` (palette precedence, packed black, name
classification and texel arithmetic), `test_team_colors.cpp` (whose colour, which
draw modules, the change of owner, the script switch), the shader-text suite, and
`godot/tests/player_house_color_test.gd`. The latter starts a seeded match,
checks distinct unit/building variants for two players, and reads back a real
unit's green-only baked house texture to verify its RGB channels.
