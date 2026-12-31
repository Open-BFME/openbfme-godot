// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0.
//
// RepulsorHelper (ZH ObjectRepulsorHelper; RW 0x68D109, vtables 0xC11ECC / 0xC11EC0, Object + 0x230): it sleeps until Object::setStatus(REPULSOR) wakes it 2 seconds
// later (RW 0x68D49B .. 0x68D4AD), takes the status away and sleeps again (RW 0x8E3C12). See GameLogic/AI/AIRepulsors.h.
#pragma once

#include "Common/GameCommon.h"
#include "GameLogic/Module/ObjectHelper.h"
#include "GameLogic/Object/Object.h"

class RepulsorHelper : public ObjectHelperShell
{
public:
	explicit RepulsorHelper(Thing *thing) : ObjectHelperShell(thing, "RepulsorHelper", "ModuleTag_RepulsorHelper") {}
	bool isUnported() const override { return false; }
	void statusSet() { setWakeFrame(getObject(), UPDATE_SLEEP(2 * LOGICFRAMES_PER_SECOND)); }
	UpdateSleepTime update() override
	{
		getObject()->setStatus(OBJECT_STATUS_REPULSOR, false);
		return UPDATE_SLEEP_FOREVER;
	}
	OBFME_MODULE_XFER(RepulsorHelper) // the shell's: the helper keeps nothing of its own (AIRepulsors.cpp)
};
