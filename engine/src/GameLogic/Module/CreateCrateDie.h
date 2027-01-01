// OpenBFME. GPL-3.0.
// CreateCrateDie uses the parsed CrateData definitions and DieMux (RotWK registry 0x64C53A; BFME2 0x0024C851).
#pragma once

#include "Common/INI.h"
#include "GameLogic/Module/DieModule.h"
#include "GameLogic/Module/MoneyEventModules.h"

#include <string>
#include <vector>

class ModuleFactory;

class CreateCrateDieModuleData : public ModuleData
{
public:
	DieMuxData m_dieMux;
	std::vector<std::string> m_crateNames;
	static void buildFieldParse(MultiIniFieldParse &parse);
};

class CreateCrateDie : public BehaviorModule, public DieModuleInterface
{
public:
	OBFME_MODULE_XFER(CreateCrateDie)
	CreateCrateDie(Thing *thing, const CreateCrateDieModuleData *data) : BehaviorModule(thing, data), m_data(data) {}
	DieModuleInterface *getDie() override { return this; }
	void onDie(const Event &event) override;
	void crc(StateHasher &hasher) const override;
	static void registerClass(ModuleFactory &factory);

private:
	const CreateCrateDieModuleData *m_data;
};
