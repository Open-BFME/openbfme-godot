# Battle lines (Enhanced, experimental)

Not in the original game. With units selected, hold the **right mouse button
and drag** to draw the front they form. The preview shows where every soldier
will stand; releasing the button gives the order.

| Input | Effect |
| --- | --- |
| Right drag | Draws the front. From left to right the units face away from you, from right to left towards you |
| A longer or shorter line | Battalions stand wider and thinner, or narrower and deeper. A line too short for all of them puts battalions behind each other |
| Mouse wheel during the drag | Next or previous formation; its name appears on screen |
| Left button or Escape during the drag | Cancels |
| Right click | The normal order, unchanged |
| Middle drag up or down | Tilts the view: up to straight above, down to just over the ground |
| Middle drag left or right | Rotates the view, unchanged |
| Middle click | Resets the view, unchanged |

Formations: **Line** (everyone side by side), **Ranks** (fighters in front,
then archers, siege engines, the unarmed) and **Cavalry on the wings** (Ranks
with the cavalry at both ends of the front row).

It needs the Enhanced game mode and the option Camera > *Battle lines*
(`OpenBFMEBattleLines`, off by default), because it takes the right drag from
scrolling the view while units are selected. The original two-button placement
(`docs/FORMATION-PLACEMENT.md`) works in both modes as before.

## How it works

- `BattleLine::arrange` (`GameLogic/AI/BattleLine.cpp`) computes the places. The
  preview and the order call the same function, so units go where the preview
  stood. Unit kinds come from the `UnitDefinition` filters of the game's
  `formationassistant.ini`, the gaps from its `ColumnPadding` / `RowPadding`.
- Every battalion of a row puts the same share of its soldiers in front, at
  least three. The space per soldier is the one of the battalion's own
  formation in the game data. Units keep their order from left to right.
- `HordeContain::standInFiles` moves the places in the battalion's slot table
  (`HordeFiles.cpp`). The table is saved and hashed already, so saves and the
  network check cover it. The battalion keeps its shape on later moves, until
  the next battle line or formation swap. Alternate formations (porcupine,
  wedge, block) and siege engines with a crew keep their own shape.
- The order is `MSG_DO_MOVETO_FORMATION` with a fifth argument, the width of the
  front; the third is the formation. A game that is not Enhanced refuses it.
- A battalion goes to its very place (`AIUpdateInterface::aiMoveToPlace`) when
  that is open ground it can reach. The normal search for a free place takes it
  for as wide as its template says, and pushes narrow neighbours aside.
- The camera's tilt (`TacticalCamera::climb`) turns around the point it looks
  at, from 5 to 88 degrees above the horizon. A low view follows the ground as
  a large ball would roll over it, so bumps do not shake it, and comes closer
  at the edge of the map instead of looking past it. It is presentation only.

## Known limits

- Near the horizon much of the sky is black: the original camera never shows it.
- The preview stops following the pointer beyond the edge of the map.
