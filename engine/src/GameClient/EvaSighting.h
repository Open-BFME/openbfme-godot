// OpenBFME. GPL-3.0.
// The sighting announcements: what TheEva says when the shroud uncovers an object ("enemy fortress sighted", a creep camp, Sauron, an inn).
//
// TARGET FACTS (RotWK 2.01, read in game.dat):
//   * Drawable::setFullyObscuredByShroud RW 0x678F54 calls RW 0x678C69 when the drawable's obscured byte (+ 0x440, DrawableShroud.h) goes from set to clear. An
//     object that was never obscured for the local player is not announced here.
//   * RW 0x678C69 needs a local player, an object and a logic frame above 5 (RW 0x678CC0). Object::isVisibleTo(local, enemies only) (RW 0x694CCC, mode 1:
//     EvaDamage::isVisibleTo) chooses the half:
//     - an enemy (RW 0x678CDC): the unit's own event, the castle's event, then EvaOnFirstSightingEventEnemy (template + 0x5B4);
//     - anything else that is not hidden (RW 0x678EEC, RW 0x67055A): EvaOnFirstSightingEventNonEnemy (+ 0x5B8).
//   * The unit's event (RW 0x678CDC .. 0x678DDF): alive, EvaEnemyObjectSightedEvent (+ 0x5AC) set, not IGNORED_IN_GUI, not announced (+ 0x445). A slave whose
//     SlavedUpdate has UseSlaverAsControlForEvaObjectSightedEvents speaks for its group; any other object only when it is the one object of its player with
//     this event in sight (RW 0x6ABABD with RW 0x672D90). When it died since it was announced (+ 0x446), EvaEnemyObjectSightedAfterRespawnEvent (+ 0x5B0)
//     replaces the event if it is set. A report TheEva takes marks the group: the slave, the slaver and every slave of the slaver (RW 0x6709A2).
//   * + 0x445 / + 0x446: Object::onDie (RW 0x699077 -> 0x67561E) turns "announced" into "announced before a death"; SlavedUpdate::onEnslave copies both from
//     the slaver's drawable to the slave's when the slave uses it as control (RW 0x6713A8). A slave's death changes its own drawable only (RW 0x67561E has
//     that one caller), so the replacement of a dead slave whose group was announced says nothing.
//   * The castle's event (RW 0x678DEC .. 0x678EC5): a STRUCTURE with a CastleMemberBehavior whose castle has EvaEnemyCastleSightedEvent (+ 0x4C); reported when the
//     castle's drawable is not marked (+ 0x114 bit 0x40), then every part of the castle is marked (RW 0x7999E2 with RW 0x6709EA), reported or not.
//   * The first sighting (RW 0x678EC8, RW 0x678EF7): once per drawable (+ 0x114 bit 0x80), alive. EvaAnnounceClientCreate's CountAsFirstSightedAnnoucement sets
//     the same bit (RW 0x8CDF5B).
//   * Every report needs an own object near (RW 0x672DFB): the local player's closest one within MiscEvaData's EnemySightedMaxVoicePositionScanRange, alive, that
//     sees the object (its vision range plus both bounding circles reach it, RW 0x6614D3), without KindOf OCL_BIT and IGNORE_FOR_EVA_SPEECH_POSITION. The voice
//     comes from there; the sighted object is where the jump-to key goes (RW 0x5DC455).
//
// INFERENCE / NOT PORTED (stop S-7774): the marks are not saved, so a loaded game may announce again (retail's drawable is saved); a slave reads its slaver's mark
// when it is uncovered, not when it is enslaved; the closest own object is searched in the player's teams, not in the partition (equal distances: the first
// one met); of several objects uncovered at once the first in the order of the drawable slots speaks; the shroud of another point of view (an observer's switch) uncovers nothing;
// the sites that cover a new object's drawable because its producer is in the fog (RW 0x862C13, RW 0x87036A, RW 0x8A27CF) and RW 0x462BAE / 0x462BEF are not
// ported: the object's own shroud status decides. BFME1 is left out: its templates name the unit's event EvaEnemyUnitSightedEvent, and when BFME1 announces it
// is unverified, so it is not read (noted at run time).
#pragma once

#include "Common/INIDataTypes.h"

#include <functional>
#include <string>

class Drawable;
class DrawableManager;
class GameLogic;
class Player;
struct LogicSnapshot;

// the marks of a drawable (RW Drawable + 0x445, + 0x446, + 0x114 bits 0x80 and 0x40)
struct EvaSightingMarks
{
	bool announced = false;       ///< + 0x445
	bool announcedBefore = false; ///< + 0x446: announced, then died
	bool firstSighted = false;    ///< + 0x114 bit 0x80
	bool castleSighted = false;   ///< + 0x114 bit 0x40

	void onDeath() // RW 0x67563E
	{
		if (announced)
		{
			announced = false;
			announcedBefore = true;
		}
	}
};

namespace EvaSighting
{
// the event, where it is said, where it happened; false: TheEva did not take it
using ReportFn = std::function<bool(const std::string &event, const Coord3D &voice, const Coord3D &where)>;

struct Context
{
	GameLogic &logic;
	DrawableManager &drawables;
	const Player *local = nullptr;
	const LogicSnapshot *presented = nullptr;
	float voiceScanRange = 0.0f; ///< MiscEvaData EnemySightedMaxVoicePositionScanRange (TheEva + 0x80)
	ReportFn report;
};

// RW 0x678C69: `d` was uncovered
void onUncovered(const Context &ctx, Drawable &d);
} // namespace EvaSighting
