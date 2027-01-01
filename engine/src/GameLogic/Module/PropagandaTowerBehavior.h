// OpenBFME. GPL-3.0.
// PropagandaTowerBehavior fields: RW 0xC5FB38 / BFME2 0xC49368.

#pragma once

#include "GameLogic/Module/DieModule.h"
#include "GameLogic/Module/UpdateModule.h"

#include <list>
#include <string>

class ModuleFactory;

class PropagandaTowerBehaviorModuleData : public ModuleData
{
public:
	float m_radius = 200.0f;
	UnsignedInt m_delayBetweenUpdates = 15;
	float m_healPercentEachSecond = 0.01f;
	float m_upgradedHealPercentEachSecond = 0.02f;
	std::string m_pulseFX;
	std::string m_upgradeRequired;
	std::string m_upgradedPulseFX;

	static void buildFieldParse(MultiIniFieldParse &p);
};

class PropagandaTowerBehavior : public UpdateModule, public DieModuleInterface
{
public:
	OBFME_MODULE_XFER(PropagandaTowerBehavior)
	PropagandaTowerBehavior(Thing *thing, const PropagandaTowerBehaviorModuleData *data);
	static void registerClass(ModuleFactory &modules);

	DieModuleInterface *getDie() override { return this; }
	void onObjectCreated() override;
	void onCapture(Player *oldOwner, Player *newOwner) override;
	void onDelete() override;
	void onDie(const DieModuleInterface::Event &event) override;
	UpdateSleepTime update() override;
	void crc(StateHasher &hasher) const override;

	const std::list<ObjectID> &insideObjects() const { return m_insideObjects; }
	UnsignedInt lastScanFrame() const { return m_lastScanFrame; }

private:
	void effectLogic(Object &obj, bool giving);
	void doScan();
	void removeAllInfluence();
	bool targetKindAllowed(const Object &obj) const;
	bool upgraded() const;
	bool upgradedForEffects() const;

	const PropagandaTowerBehaviorModuleData *m_data;
	UnsignedInt m_lastScanFrame = 0;
	std::list<ObjectID> m_insideObjects;
};
