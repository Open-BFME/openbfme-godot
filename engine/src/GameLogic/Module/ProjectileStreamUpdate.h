// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0
// (Include/GameLogic/Module/ProjectileStreamUpdate.h, Source/GameLogic/Object/Update/ProjectileStreamUpdate.cpp).
//
// ProjectileStreamUpdate: tracks a ring buffer of up to 20 projectile ObjectIDs for streamed projectile
// weapons (e.g. flamethrower / oil streams), culling expired front entries and self-destructing once
// empty and the owning object is gone.
//
// TARGET FACTS (RotWK 2.01 game.dat; engine/data/rotwk-201/module-registry.json):
//   * Registered as Behavior module "ProjectileStreamUpdate" (type 0, interface mask 1 =
//     MODULEINTERFACE_UPDATE, create RW 0x64f9f3, createData RW 0x654ad2 [empty ModuleData, no fields],
//     vtable RW 0xc07a30, registration site RW 0x65a168).
//
// DONOR FACTS (Open-BFME/BFME2-Rebuild: include/GameLogic/Module/ProjectileStreamUpdate.h,
//   src/Code/GameEngine/Source/GameLogic/Object/Update/ProjectileStreamUpdate.cpp):
//   * Constructor (BFME2 0x0033EE25): initializes m_projectileIDs[20] to INVALID_ID, m_owningObject =
//     INVALID_ID, m_nextFreeIndex = 0, m_firstValidIndex = 0, m_targetObject = INVALID_ID,
//     m_targetPosition = {0, 0, 0}.
//   * addProjectile (BFME2 0x0033EEE2): sets m_owningObject if INVALID_ID; inserts an INVALID_ID gap in
//     the ring when target object or target position changes; appends newID and advances m_nextFreeIndex % 20.
//   * setPosition (BFME2 0x0033EF86): moves this module's object via setPosition(newPosition).
//   * cullFrontOfList (BFME2 0x0033F033): advances m_firstValidIndex while != m_nextFreeIndex and front
//     ObjectID is no longer live.
//   * considerDying (BFME2 0x0033F06B): true iff m_firstValidIndex == m_nextFreeIndex && m_owningObject !=
//     INVALID_ID && owning object is gone.
//   * getAllPoints (BFME2 0x0033F090): unrolls ring [m_firstValidIndex, m_nextFreeIndex) into flat points
//     array; live projectiles contribute their position, holes/dead entries contribute {0, 0, 0}.
//   * update (BFME2 0x0033F11F): cullFrontOfList(); if (considerDying()) destroyObject(getObject());
//     returns UPDATE_SLEEP_NONE.
//   * xfer (BFME2 0x0033EF8E): transfers UpdateModule, 20 projectile IDs, m_nextFreeIndex, m_firstValidIndex,
//     m_owningObject, m_targetObject, m_targetPosition.
//
// INFERENCE:
//   * getAllPoints reads each live projectile's Object::getPosition() (retail reads Drawable::getPosition(),
//     which mirrors Object position in headless simulation).
//   * Native save version 2 stores the full ProjectileStreamUpdate state with closed-set range checks on
//     m_nextFreeIndex and m_firstValidIndex (0 .. MAX_PROJECTILE_STREAM - 1); version 1 loads pre-port saves
//     that stored an UnportedUpdateModule shell (xferUpdateModule + legacy uint32 call count).

#pragma once

#include "Common/INIDataTypes.h"
#include "Common/Module.h"
#include "GameLogic/Module/UpdateModule.h"

#include <array>

class ModuleFactory;

class ProjectileStreamUpdate : public UpdateModule
{
public:
	enum
	{
		MAX_PROJECTILE_STREAM = 20 ///< BFME2 / ZH ring buffer capacity (% 20)
	};

	OBFME_MODULE_XFER(ProjectileStreamUpdate)
	ProjectileStreamUpdate(Thing *thing, const ModuleData *data);
	~ProjectileStreamUpdate() override = default;

	static void registerClass(ModuleFactory &modules);

	void addProjectile(ObjectID sourceID, ObjectID newID, ObjectID victimID, const Coord3D *victimPos);
	void setPosition(const Coord3D *newPosition);
	void getAllPoints(Coord3D *points, int *count) const;

	UpdateSleepTime update() override;
	void crc(StateHasher &hasher) const override;

	ObjectID owningObject() const { return m_owningObject; }
	ObjectID targetObject() const { return m_targetObject; }
	const Coord3D &targetPosition() const { return m_targetPosition; }
	int nextFreeIndex() const { return m_nextFreeIndex; }
	int firstValidIndex() const { return m_firstValidIndex; }

protected:
	void cullFrontOfList();
	bool considerDying() const;

private:
	std::array<ObjectID, MAX_PROJECTILE_STREAM> m_projectileIDs{}; ///< BFME2 +0x20
	int m_nextFreeIndex = 0;                                       ///< BFME2 +0x70
	int m_firstValidIndex = 0;                                     ///< BFME2 +0x74
	ObjectID m_owningObject = INVALID_ID;                          ///< BFME2 +0x78
	ObjectID m_targetObject = INVALID_ID;                          ///< BFME2 +0x7C
	Coord3D m_targetPosition{ 0.0f, 0.0f, 0.0f };                  ///< BFME2 +0x80
};
