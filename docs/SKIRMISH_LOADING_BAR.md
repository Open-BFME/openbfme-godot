# Skirmish loading-bar presentation

Progress callbacks render the existing LoadScreen.apt bar with buffer swapping
enabled, so synchronous loading updates reach the window. The initial 0% is
presented before synchronous loading begins. The Skirmish host requests
`weighted_progress` and presents 100% when the opening world is ready.
Other callers keep the one-argument retail callback. The simulation report
still records the original milestones.

For a local windowed Skirmish, the native loader accounts for the first
82% of a fresh load. Within that share, the engine weights match setup,
effects, terrain, scenery, models and unit preparation. Where counts are
available it reports completed files, chunks, variants and object slots.
The remaining stages cover weather, audio, a draw with the actual lighting
and effects, and the HUD. Weights are estimates. A synchronous operation
without callbacks holds the current caption until it returns.

Restart presents the full loading cards before releasing the old game.
Rebuilding the rules accounts for the first 40% of a local restart when
the cards are available. A worker counts completed files against the last
base load on the same mount. The remaining 60% uses the fresh load stages.
The restored lobby supplies the map preview and starting positions without
saving the resolved random choices as preferences.

The ring stays still behind the cards. When they close, the same live
viewport covers the initial world and the HUD, including both Palantir
passes. With the simulation held on its opening frame, the ring moves for
about a second. It then fades out over 0.32 seconds. The last submitted cards stay at
100% while the HUD prepares the local builders' placement previews. This
takes as long as the actual work, without a timer. The world pass has
already prepared construction models in each starting builder's team
colour and direct spawns for opening spell choices. The two caches are
separate. A cursor uses its own translucent instancers.

On a local match exit the engine copies the final results before resetting
the world. Finish the score panel's opening fade before presenting the
first graph so the bright rune backdrop stays behind the standings.
The local score screen can process input while a worker releases the old
stores and reloads the base rules. Skirmish uses its independent setup
copies during the reset. An operation that needs the live stores, including
starting another game, joins the worker before using them. Network matches retain the synchronous reset.
Continue uses the Solo Play opener for Skirmish, restoring the rune backdrop and the
transition back to Main Menu.

Earlier validation on macOS (before weighted progress): four existing loading-screen tests (83 assertions), a
headless scripted Skirmish, and a windowed scripted Skirmish. A render-frame
observer confirmed progress from 0% through 100% before gameplay; the completed
bar was captured and visually inspected. The immediate-entry follow-up also
completed a scripted match with no load errors.
