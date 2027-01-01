// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (CaveContain.h).
//
// CaveContain: a cave entrance. All caves with the same CaveIndex are one network (GameLogic/System/CaveSystem.h): who enters one can leave by any other, and
// the first occupant's player owns every cave of the network until the last occupant is out.
//
// TARGET FACTS, read in RotWK 2.01 and BFME2 1.06 (the same instructions in both, addresses aside):
//   * create RW 0x64B47C / BFME2 0x64B797, createData RW 0x657425 / BFME2 0x657714, type MODULETYPE_BEHAVIOR, interface mask 95; constructor RW 0x869713 /
//     BFME2 0x866630: + 0x100 "needs onBuildComplete" 1, + 0x104 the cave index 0, + 0x108 the original team 0;
//   * field table RW 0xC04E28 / BFME2 0xBEEAC8 after OpenContain's (RW 0xC59F30) and the DieMux (RW 0xC76BD8, extra 8): CaveIndex + 0x98 (parseInt RW 0x42EC5E,
//     default 0);
//   * create interface: onCreate RW 0x869863 / BFME2 0x866780 (the data's index), onBuildComplete RW 0x869873 / BFME2 0x866790 (once: the index registered,
//     the tracker's onTunnelCreated);
//   * contain table RW 0xC5A0F0: getContainMax RW 0x86961A, the count RW 0x869602, the list RW 0x869632, isValidContainerFor RW 0x8695DF (the tracker's alone:
//     no OpenContain filter, no relationship test), addToContainList RW 0x86956C, all the tracker's (BFME2 0x86651C, 0x866504, 0x866534, 0x8664E1, 0x86646E);
//     slot 0xE8 (is it contained here) is OpenContain's and reads this module's own, always empty list;
//   * onContaining RW 0x8695B9 / BFME2 0x8664BB: OpenContain's, DISABLED_HELD, then slot 0x50 recalcApparentControllingPlayer RW 0x869A5A / BFME2 0x866977:
//     the original team is noted once; one occupant: every cave of the network goes to the occupant's player's default team; none: back to the original team;
//   * changeTeamOnAllConnectedCaves RW 0x86992B / BFME2 0x866848: each cave of the tracker's id list notes its team (or forgets it) and changes team through
//     Object::defect(team, 0) RW 0x6996DC;
//   * removeFromContain RW 0x8697AC / BFME2 0x8666C9: not in the tracker: nothing; else the tracker's removal, onRemoving, Object::onRemovedFrom RW 0x69024C;
//     onRemoving RW 0x8699BF / BFME2 0x8668DC: OpenContain's, no longer held, back in the world at this cave, shown; an empty network goes back to the original
//     team and the leaver loses the model condition GARRISONED (10); removeAllContained RW 0x869B33 / BFME2 0x866A50: a copy of the tracker's list;
//   * onDie RW 0x869807 / BFME2 0x866724: the DieMux test, not UNDER_CONSTRUCTION, then the tracker's onTunnelDestroyed RW 0x8FA4E8 (its occupants count as
//     entered by the first cave left). The last cave's occupants stay in the network: nobody is let out and nobody dies;
//   * tryToSetCaveIndex RW 0x8698B4 / BFME2 0x8667D1 (the script action SET_CAVE_INDEX, RW 0x7C18C5 / BFME2 0x7C0E32): only between empty networks;
//   * xfer RW 0x869655 / BFME2 0x866577: OpenContain's, version, the flag, the index, the original team's id.
// NOT PORTED, all client: the indicator colour at the end of slot 0x50 and the unload sound of onRemoving (main slot 0x58).

#pragma once

#include "Common/Team.h"
#include "GameLogic/Module/MoneyEventModules.h" // DieMuxData
#include "GameLogic/Module/OpenContain.h"
#include "GameLogic/Object/Contain/OpenContainRuntime.h"

class ModuleFactory;
class TunnelTracker;

class CaveContainModuleData : public ModuleData
{
public:
	DieMuxData m_dieMux;
	OpenContainModuleData m_open;
	int m_caveIndex = 0; ///< + 0x98 CaveIndex
	static void buildFieldParse(MultiIniFieldParse &p);
};

class CaveContain : public OpenContain, public CreateModuleInterface
{
public:
	OBFME_MODULE_XFER(CaveContain)
	CaveContain(Thing *thing, const CaveContainModuleData *data);

	// ---- BehaviorModule ----
	CreateModuleInterface *getCreate() override { return this; }
	void onDelete() override;
	void crc(StateHasher &hasher) const override;
	// ---- CreateModuleInterface ----
	void onCreate() override;
	void onBuildComplete() override;
	// ---- DieModuleInterface ----
	void onDie(const DieModuleInterface::Event &event) override;
	// ---- ContainModuleInterface ----
	const ContainedItemsList *getContainedItemsList() const override;
	unsigned getContainCount() const override;
	bool addToContain(Object *obj) override;
	void removeFromContain(Object *obj) override;
	bool isValidContainerFor(const Object &obj, bool checkCapacity, bool checkPath) const override;
	int getContainMax() const override;
	void removeAllContained() override;

	// the script action's call: does nothing unless both networks are empty
	void tryToSetCaveIndex(int newIndex);
	int caveIndex() const { return m_caveIndex; }
	TeamID originalTeamID() const { return m_originalTeamID; }
	TeamID liveOriginalTeamID() const; ///< the same, none once that team is gone
	// the network of this cave's index; null before a cave of the index is complete
	TunnelTracker *tracker() const;
	// the object's cave module (RW 0x7C18E7's loop over behaviour slot 0x40), null without one
	static CaveContain *of(const Object &obj);

	static void registerClass(ModuleFactory &factory);

protected:
	void onContaining(Object *obj, bool wasSelected) override;
	void onRemoving(Object *obj) override;
	void addToContainList(Object *obj) override;
	bool isEntryListed(const Object &obj) const override;

private:
	void recalcNetworkOwner();                                             // contain slot 0x50
	void changeTeamOnAllConnectedCaves(Team *newTeam, bool noteOriginals); // RW 0x86992B
	Team *originalTeam() const;
	void joinNetwork();  // registerNewCave and onTunnelCreated, the common part of onBuildComplete and tryToSetCaveIndex
	void leaveNetwork(); // unregister from the tracker and hand off (or clear) riders, shared by onDie and onDelete

	const CaveContainModuleData *m_data;
	bool m_needToRunOnBuildComplete = true;       // + 0x100
	int m_caveIndex = 0;                          // + 0x104
	TeamID m_originalTeamID = TEAM_ID_INVALID;    // + 0x108 (a Team pointer in retail; the id here, so a team that is gone reads as none)
};
