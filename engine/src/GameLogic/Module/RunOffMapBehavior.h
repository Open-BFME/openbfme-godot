// OpenBFME. GPL-3.0. RunOffMapBehavior (issue #631); editions: both RotWK 2.01 and BFME2 1.06, whose code is the same but for member offsets.
//
// Sends its unit running off the map. Retail use: the riderless Gondor and Theoden cavalry horses flee as soon as they are made; the mumakil and two
// cinematic riders only when triggered (RequiresSpecificTrigger).
//
// TARGET FACTS (read from each edition's game.dat):
//   * field table RW 0xC59698 / BFME2 0xC42F70: RunToLocation (+ 0x08, a Coord2D: RW 0x42F298; nothing reads it), RequiresSpecificTrigger (+ 0x10),
//     RunOffMapWaypointName (+ 0x14), DieOnMap (+ 0x18).
//   * onObjectCreated (slot 5, RW 0x865321 / BFME2 0x862213): triggerFlee unless RequiresSpecificTrigger. It runs inside the object's construction, before
//     the maker places it, so the point ahead is measured from the map's origin at angle 0, as in retail.
//   * triggerFlee (RW 0x86540A / BFME2 0x8622FC): nothing without an AI; the target is the named waypoint, else 500 (RW 0xBDD97C) ahead on the ground. When
//     the quick path test (RW 0x6F5BB0) finds no way there, the last damage's source gets the kill (RW 0x6955BC) and the unit dies (RW 0x698EC3(8, 0)).
//     Else AI command 0x41 (DieOnMap) or 0x38 from CMD_FROM_AI (AIRunOffMapState.h), status 0x32 (FLEE_OFF_MAP) and model condition 0xFC (RUNNING_OFF_MAP).
//   * Object::runOffMapOrDie (RW 0x699282 / BFME2 0x698893): the kill credit; with this module the unit leaves its horde (the horde interface's slot 0x38, RW 0x87393E) and
//     triggerFlee runs, true; without it the unit is killed, false.
//   * xfer: slot 3, RW 0x9933FE: a version and BehaviorModule's. No member of its own.
// NOT PORTED here: the callers other than DetachableRiderUpdate: the rampage state's (RW 0x7518C9: no such state yet, so nothing triggers a mumakil), and the
// burning death's (RW 0x751CF4), which keeps its kill (AIBurningDeathState.cpp).
// DONOR: Open-BFME/BFME2-Rebuild RunOffMapBehavior.h, RunOffMapBehaviorModuleData.h (the names).

#pragma once

#include "Common/INIDataTypes.h"
#include "GameLogic/Module/BehaviorModule.h"

#include <string>

class ModuleFactory;
class MultiIniFieldParse;

class RunOffMapBehaviorModuleData : public ModuleData
{
public:
	Coord2D m_runToLocation{ 0.0f, 0.0f };  ///< RunToLocation (+ 0x08), read by nothing
	bool m_requiresSpecificTrigger = false; ///< RequiresSpecificTrigger (+ 0x10)
	std::string m_runOffMapWaypointName;    ///< RunOffMapWaypointName (+ 0x14)
	bool m_dieOnMap = false;                ///< DieOnMap (+ 0x18)
	static void buildFieldParse(MultiIniFieldParse &p);
};

class RunOffMapBehavior : public BehaviorModule
{
public:
	OBFME_MODULE_XFER(RunOffMapBehavior)
	RunOffMapBehavior(Thing *thing, const RunOffMapBehaviorModuleData *data) : BehaviorModule(thing, data), m_data(data) {}
	void onObjectCreated() override; // RW 0x865321 / BFME2 0x862213
	void triggerFlee();              // RW 0x86540A / BFME2 0x8622FC
	static bool runOffMapOrDie(Object &obj);       // RW 0x699282
	static void creditLastDamager(Object &victim); // RW 0x6992AF .. 0x6992E3: the body's last damage's source scores the kill
	static void registerClass(ModuleFactory &factory);

private:
	const RunOffMapBehaviorModuleData *m_data;
};
