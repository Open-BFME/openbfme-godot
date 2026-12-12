// OpenBFME. GPL-3.0.
// See GameLogic/StructureStops.h.

#include "GameLogic/StructureStops.h"

std::vector<std::string> StructureStops::lines()
{
	return {
		"[S-340] structure collapse: StructureCollapseUpdate follows RW 0x8A7D1D (phases, the logic random draws in retail order, the fall under GameData Gravity, the POST_RUBBLE state, DestroyObjectWhenDone); "
		"the FX lists and OCLs a phase fires are the client's / the OCL lane's (the random pick is drawn, the use counted: a retail OCL may draw more logic random numbers), the drawable shudder "
		"(client random) and instance matrix, the BoneFXUpdate stop and the deselection (InGameUI forgets a destroyed object) are not ported; StructureToppleUpdate (lane TOPPLE-1) runs (S-345): its FX lists are the client's (handed to it as FX events), its OCLs are created",
		"[S-345] structure topple: StructureToppleUpdate follows RW 0x8A92EA / 0x8A96A0 / 0x8A950A / 0x8A8FA5 (the direction away from the killer, the logic random draws in retail order, the crushing weapon fired along the fall line, retail's xfer RW 0x8A8F1B); not exact: the script topple direction (ScriptEngine::adjustToppleDirection after RW 0x8A92EA's direction, set by NAMED_SET_TOPPLE_DIRECTION, script action 230, which has no case: S-1180) is never applied, onDie has no RotWK address in the decomp notes (BFME2 0x8A5E5B), the deselection and the body's particle systems are the client's",
		"[S-346] rubble rise: RubbleRiseUpdate follows RW 0x8A85D0 (the object needs a drawable and POST_RUBBLE (bit 59) to start; phases INITIAL and BURST at once, then BURST when logic random(1, BigBurstFrequency) == 1 else DELAY every [MinBurstDelay, MaxBurstDelay] frames; the piece rises to the terrain's layer height at (-gravity) * (1 - RubbleRiseDamping) * 20 per frame with the logic random draws of RW 0x6D332E's order; at the top POST_RUBBLE becomes POST_COLLAPSE (bit 60) and the module sleeps for ever) and RW 0x8A83F6 / 0x8A83CE (onDie resets to waiting and wakes); not ported: the drawable's shudder and its instance matrix (client random), the body's particle systems, doRubbleDoneStuff's bone FX stop (S-340), the FX and OCL lists (the logic draws are made and the FX names go to the client as events; an OCL would create objects); MinRubbleRiseDelay / MaxRubbleRiseDelay (data +0x38 / +0x3C) and the INI's RubbleHeight (+0x50) are parsed and read by no slot of the class (the target height is the terrain's), so a mod that expects a delayed or a fixed-height rise sees neither; INFERENCE: without an AI world (no pathfinder mounted) the target height is the terrain's ground height, not the layer height of RW 0x8A87AD",
		"[S-341] geometry: the collapse height (RW 0xAD1920), the pathfinder footprint (RW 0x936B7D) and the bounding circle / sphere of the combat distance and the footprint size (RW 0xAD2860) "
		"read every shape of the template's Geometry rows (lane PATH-2) with the object's own active flags (Object::geometryShapes, Object + 0xA8: the GeometryUpgrade "
		"and gate shape switches, lane MODCOMPAT-MOD1), the building placement overlap (BuildPlacement::footprintsOf) counts every active shape and LARGE_RECTANGLE_PATHFIND boxes use shape 0 only (INFERRED: their RW readers were not traced)",
		"[S-342] damage state: ActiveBody::updateDamageState sets the model conditions DAMAGED / REALLYDAMAGED / RUBBLE, not while the object is UNDER_CONSTRUCTION "
		"unless dead (RW 0x8C3290 -> vslot 0x94; INFERENCE: the flags vslot 0x94 sets are ZH Drawable::reactToBodyDamageStateChange's) and, for a STRUCTURE entering RUBBLE, re-enters its pathfinder footprint, resets its ExperienceTracker (RW 0x8C1BB7 -> 0x79DA66, BFME2 decomp ActiveBodyDamageState.cpp:54-59), sets NO_COLLISIONS and releases its command points (RW 0x8C2A5D, 0x8C1BB7); not ported: the "
		"rubble geometry height (StructureRubbleHeight: it changes the object's shape heights; only the shapes' active flags are per object here), RemoveUpgradesOnDeath, the attribute modifier pool clear of 0x8C1BB7's tail, the Damaged / ReallyDamaged attribute modifiers, the "
		"Bookend variant of WALK_ON_TOP_OF_WALL templates and the per-call repeat of the RUBBLE work (RW 0x8C2DD4); the side stages (SIEGE damage over four sides, "
		"DESTROYED_FRONT / RIGHT / BACK / LEFT and their DamageCreationList chunks, RW 0x8C2C5D .. 0x8C2EF1, 0x8C3CB8, Object RW 0x6903B6) run since lane BLDGDEBRIS-1",
		"[S-343] body classes: RespawnBody classes a lethal hit (CanRespawn, PermanentlyKilledByFilter) and tells the RespawnUpdate (RW 0x8B3349 / 0x8B3744, lane HERO-1: S-851 .. "
		"S-854); DelayedDeathBody follows RW 0x8C5828 (the FX list is the client's, `checked` has no setter caller yet) and needs LifetimeUpdate (ported: RW 0x7A7F8B, no HULK lifetime "
		"override); SymbioticStructuresBody forwards to a symbiote body that nothing links yet (the writer of RW object + 0x104 was not found; an unlinked one answers health 0 and takes no damage); "
		"CastleMemberBehavior's DAMAGE interface sets its breached flag and counts the EVA, the castle's alert (RW 0x79B374) and the consumer of KeepDeathKillsEverything were not found",
	};
}
