# Skirmish loading-bar presentation

Progress callbacks render the existing LoadScreen.apt bar with buffer swapping
enabled, so synchronous loading updates reach the window. The initial 0% is
presented before synchronous loading begins. The Skirmish host requests
`weighted_progress` and presents 100% at the successful handoff to gameplay.
Other callers keep the one-argument retail callback. The simulation report
still records the original milestones.

The display uses estimated phase weights because the model lists become
available during loading. The match setup accounts for the first 20 points.
Terrain begins at 21%, scenery at 35%, models at 55%, live units at 90%,
shader preparation at 94% and final setup at 99%. Within scenery and models,
each completed item advances its share of the phase. Local colour variants
count as separate model jobs. Within a stage, the screen combines rapid
updates to avoid waiting for a buffer swap for every percentage point.
Each stage change and each shader batch gets a draw even if its
percentage repeats. These estimates describe work, not time remaining.
A synchronous operation without callbacks holds the caption until it returns.

On Skirmish restart, keep the Esc menu's live ring moving during teardown
and between files when rules reload. Hold the ring still while the players'
loading screen is visible, including on initial load. Resume its clock without
adding elapsed loading time when the screen closes. Restore
the covered lobby from the resolved match so its map components can populate
the loading screen. This preview must never save the resolved random choices
as lobby preferences.

The game world stays hidden while it is being constructed, so unfinished terrain
does not show through the loading artwork. Its original visibility is restored
on both successful and failed loads.

On a local match exit the engine copies the final results before resetting
the world. Finish the score panel's opening fade before presenting the
first graph so the bright rune backdrop stays behind the standings.
The first draw includes the axis labels. The regular frame loop resumes
when the old game releases its resources.
Continue uses the Solo Play opener for Skirmish, restoring the rune backdrop and the
transition back to Main Menu.

Earlier validation on macOS (before weighted progress): four existing loading-screen tests (83 assertions), a
headless scripted Skirmish, and a windowed scripted Skirmish. A render-frame
observer confirmed progress from 0% through 100% before gameplay; the completed
bar was captured and visually inspected. The immediate-entry follow-up also
completed a scripted match with no load errors.
