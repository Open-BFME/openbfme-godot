// OpenBFME. GPL-3.0.
#pragma once
#include "GameLogic/Module/AIUpdate.h"

// Idle wandering shared by AnimalAIUpdate and non-WildBeast WanderAIUpdate.
// Donor: Open-BFME-2 AnimalAIUpdate.cpp / WanderAIUpdate.cpp (see implementation).
class AmbientAIUpdate final : public AIUpdateInterface
{
public:
	AmbientAIUpdate(Thing *thing, const ModuleData *data, bool animal);
	UpdateSleepTime update() override;
	void crc(StateHasher &h) const override;
	OBFME_MODULE_XFER(AmbientAIUpdate)
	void xferAIStateBody(Xfer &x) override;
	static const char *stopLine();
	static void registerAnimal(class ModuleFactory &modules); ///< binds AnimalAIUpdate
	float safePathRadius() override;                         ///< RW 0x668F87: + (int) Object + 0x1AC
	void safePathSearched() override { m_fleeExtra = 0.0f; } ///< RW 0x668FD1
private:
	bool onGroundLayer(const Coord3D &at); ///< RW 0x881FCC
	bool m_animal;
	int m_percentage = 50, m_distance = 10, m_radius = 10, m_range = 20;
	// AnimalAIUpdateModuleData + 0x68 FleeDistance (default 100, data constructor RW 0x64BB4D) and + 0x78 UpdateTimer
	// (default 10, RW 0x64BB3D), both read by the enemy scan of RW AnimalAIUpdate::update 0x882058. UpdateTimer is an
	// unsigned int in the data (parser RW 0x42EC5E); held as int like the other fields of this module.
	int m_fleeDistance = 100, m_updateTimer = 10;
	int m_condition = -1;
	bool m_wildBeast = false, m_selectable = true;
	bool m_processed = false;
	ObjectID m_fleeFrom = INVALID_ID; ///< + 0x4AC: the enemy it runs from, forgotten when idle
	float m_fleeExtra = 0.0f;         ///< Object + 0x1AC: written only by the animal (RW 0x8824A0), kept here
	bool m_returning = false;         ///< + 0x4BD
	Coord3D m_origin{ 0, 0, 0 };
};
