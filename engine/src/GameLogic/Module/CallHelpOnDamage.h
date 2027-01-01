// OpenBFME. GPL-3.0.
// CallHelpOnDamage: both editions use the same fields and call path (RotWK module registry 0x650CC3; BFME2 0x00250F25).
#pragma once

#include "Common/INI.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Module/DamageModule.h"
#include "GameLogic/ObjectFilter.h"

class ModuleFactory;

class CallHelpOnDamageModuleData : public ModuleData
{
public:
	CallHelpOnDamageModuleData();
	unsigned m_damageTypes = 0xFFFFFFFFu;
	float m_radius = 100.0f;
	UnsignedInt m_delay = 20;
	bool m_moveToAttacker = false;
	ObjectFilter m_filter;
	static void buildFieldParse(MultiIniFieldParse &parse);
};

class CallHelpOnDamage : public BehaviorModule, public DamageModuleInterface
{
public:
	OBFME_MODULE_XFER(CallHelpOnDamage)
	CallHelpOnDamage(Thing *thing, const CallHelpOnDamageModuleData *data);
	DamageModuleInterface *getDamage() override { return this; }
	void onDamage(const DamageInfo &info) override;
	void onBodyDamageStateChange(const DamageInfo *, BodyDamageType, BodyDamageType) override {}
	void crc(StateHasher &hasher) const override;
	static void registerClass(ModuleFactory &factory);

private:
	const CallHelpOnDamageModuleData *m_data;
	UnsignedInt m_nextCallFrame = 0;
};
