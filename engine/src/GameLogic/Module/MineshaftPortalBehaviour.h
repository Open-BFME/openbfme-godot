// OpenBFME. GPL-3.0.
//
// MineshaftPortalBehaviour: makes a container (a tunnel network's building) a portal of its player's mineshaft network. The pathfinder leads a unit to one of
// them, the unit enters it, and the mineshaft it is to come out of lets it out.
//
// TARGET FACTS, read in RotWK 2.01 and BFME2 1.06 (the same instructions in both, addresses aside):
//   * data (constructor RW 0x7750F1 / BFME2 0x772DB8, both bytes clear): the UpgradeMux table first, then RW 0xC592F8 / BFME2 0xC42B10: AllowEnemies and
//     AllowNonSkirmishAIUnits (parseBool);
//   * module constructor RW 0x7753CA / BFME2 0x773096: UpdateModule with the die and create interfaces; no object waits, no portal, not built;
//   * onBuildComplete RW 0x7750CE / BFME2 0x772DA6: built. onDie RW 0x775715 / BFME2 0x7733B5: the portal goes, not built; no DieMux is asked. The destructor
//     removes the portal too;
//   * createPortal RW 0x775C56 / BFME2 0x7738F6: once: a waypoint 10 in front of the object's local bounds (RW 0xAD2040, the maths of
//     FakePathfindPortalBehaviour's first waypoint, PortalModules::portalOffset) on the ground, of type 8, owned by the object, with the data's two flags,
//     not yet in the pathfinder (createWaypoint RW 0x775133 / BFME2 0x772DFA); it joins the controlling player's network;
//   * destroyPortal RW 0x7756D3 / BFME2 0x773373: it leaves the network and is deleted;
//   * addObjectToExit RW 0x775804 / BFME2 0x7734A4: the unit's id is appended (the mover calls it when the unit's path runs through the network,
//     RW 0x669F1B .. 0x66A03C);
//   * update RW 0x775ED0 / BFME2 0x773B70, every frame once built: createPortal, then every waiting object that is in this container now is told to leave it
//     (from the AI: a HORDE aiHordeExit, another aiExit) and forgotten; a horde whose members are still on their way in waits (horde slot 0xF4);
//   * DoXfer RW 0x775D6F / BFME2 0x773A0F: UpdateModule, version, the waypoint's id, created, not built, the waiting ids. A load adds the waypoint to the
//     network again; here the network is saved itself (MineshaftPortalNetworkManager.h).
// PORT NOTE: without a container on the object retail reads through a null pointer at the first update; here it is reported and there is no portal.
// No object of either game uses the module.

#pragma once

#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Module/DieModule.h"
#include "GameLogic/Module/UpdateModule.h"
#include "GameLogic/Module/UpgradeModule.h"

#include <vector>

class ModuleFactory;

class MineshaftPortalBehaviourModuleData : public UpgradeModuleData
{
public:
	bool m_allowEnemies = false;            // RW + 0x138, BFME2 + 0x118
	bool m_allowNonSkirmishAIUnits = false; // RW + 0x139, BFME2 + 0x119
	static void buildFieldParse(MultiIniFieldParse &p);
};

class MineshaftPortalBehaviour : public UpdateModule, public CreateModuleInterface, public DieModuleInterface
{
public:
	OBFME_MODULE_XFER(MineshaftPortalBehaviour)
	MineshaftPortalBehaviour(Thing *thing, const MineshaftPortalBehaviourModuleData *data) : UpdateModule(thing, data), m_data(data) {}
	CreateModuleInterface *getCreate() override { return this; }
	DieModuleInterface *getDie() override { return this; }
	void onCreate() override {}
	void onBuildComplete() override { m_needsBuildComplete = false; }
	void onDie(const DieModuleInterface::Event &event) override;
	void onDelete() override { destroyPortal(); }
	UpdateSleepTime update() override;
	void crc(StateHasher &hasher) const override;

	void addObjectToExit(const Object &obj);
	int waypoint() const { return m_waypoint; }
	const std::vector<ObjectID> &objectsToExit() const { return m_objectsToExit; }

	static MineshaftPortalBehaviour *of(const Object *obj);
	static void registerClass(ModuleFactory &factory);

private:
	void createPortal();
	void destroyPortal();

	const MineshaftPortalBehaviourModuleData *m_data;
	std::vector<ObjectID> m_objectsToExit;     // RW + 0x28
	int m_waypoint = PathfindWaypoint::NO_ID;  // RW + 0x34
	bool m_portalCreated = false;              // RW + 0x38
	bool m_needsBuildComplete = true;          // RW + 0x39
};
