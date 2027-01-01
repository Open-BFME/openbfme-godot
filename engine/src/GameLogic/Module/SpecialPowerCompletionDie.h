// OpenBFME. GPL-3.0.
// SpecialPowerCompletionDie records the completed power and creator for script conditions.
#pragma once

#include "Common/INI.h"
#include "GameLogic/Module/DieModule.h"
#include "GameLogic/Module/MoneyEventModules.h"

#include <string>

class ModuleFactory;
class SpecialPowerTemplate;

class SpecialPowerCompletionDieModuleData : public ModuleData
{
public:
	DieMuxData m_dieMux;
	std::string m_specialPowerName;
	const SpecialPowerTemplate *m_specialPower = nullptr;
	static void buildFieldParse(MultiIniFieldParse &parse);
};

class SpecialPowerCompletionDie : public BehaviorModule, public DieModuleInterface
{
public:
	OBFME_MODULE_XFER(SpecialPowerCompletionDie)
	SpecialPowerCompletionDie(Thing *thing, const SpecialPowerCompletionDieModuleData *data) : BehaviorModule(thing, data), m_data(data) {}
	DieModuleInterface *getDie() override { return this; }
	void onDie(const Event &event) override;
	void setCreator(ObjectID creator) { if (!m_creatorSet) { m_creator = creator; m_creatorSet = true; } }
	void crc(StateHasher &hasher) const override;
	static void registerClass(ModuleFactory &factory);

private:
	const SpecialPowerCompletionDieModuleData *m_data;
	ObjectID m_creator = INVALID_ID;
	bool m_creatorSet = false;
};
