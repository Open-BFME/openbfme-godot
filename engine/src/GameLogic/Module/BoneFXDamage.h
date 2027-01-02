// OpenBFME. GPL-3.0.
// BoneFXDamage forwards body transitions to the paired BoneFXUpdate module (RotWK module registry 0x650AB5; BFME2 0x00250D17).
#pragma once

#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Module/DamageModule.h"

class ModuleFactory;

class BoneFXDamage : public BehaviorModule, public DamageModuleInterface
{
public:
	OBFME_MODULE_XFER(BoneFXDamage)
	BoneFXDamage(Thing *thing, const ModuleData *data) : BehaviorModule(thing, data) {}
	DamageModuleInterface *getDamage() override { return this; }
	void onDamage(const DamageInfo &) override {}
	void onBodyDamageStateChange(const DamageInfo *, BodyDamageType oldState, BodyDamageType newState) override;
	void onObjectCreated() override;
	void crc(StateHasher &hasher) const override;
	static void registerClass(ModuleFactory &factory);
};
