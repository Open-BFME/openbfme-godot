// OpenBFME. GPL-3.0.
// Field table: RW 0xC66600 / BFME2 0xC4FF58.

#pragma once

#include "GameLogic/Module/SpecialAbilityModules.h"

#include <array>
#include <string>

class ModuleFactory;
class SpecialPowerTemplate;

enum class BattlePlanStatus : int
{
	None,
	Bombardment,
	HoldTheLine,
	SearchAndDestroy
};

enum class BattlePlanTransition : int
{
	Idle,
	Unpacking,
	Active,
	Packing
};

struct BattlePlanBonuses
{
	float armorScalar = 1.0f;
	int bombardment = 0;
	int searchAndDestroy = 0;
	int holdTheLine = 0;
	float sightRangeScalar = 1.0f;
	KindOfMaskType validKindOf{};
	KindOfMaskType invalidKindOf{};
};

class BattlePlanUpdateModuleData : public ModuleData
{
public:
	std::string m_specialPowerTemplateName;
	const SpecialPowerTemplate *m_specialPowerTemplate = nullptr;
	UnsignedInt m_bombardmentPlanAnimationFrames = 0;
	UnsignedInt m_holdTheLinePlanAnimationFrames = 0;
	UnsignedInt m_searchAndDestroyPlanAnimationFrames = 0;
	UnsignedInt m_transitionIdleFrames = 0;
	std::array<std::string, 3> m_bombardmentSounds{};
	std::array<std::string, 4> m_searchAndDestroySounds{};
	std::array<std::string, 3> m_holdTheLineSounds{};
	std::string m_bombardmentMessageLabel;
	std::string m_searchAndDestroyMessageLabel;
	std::string m_holdTheLineMessageLabel;
	KindOfMaskType m_validMemberKindOf{};
	KindOfMaskType m_invalidMemberKindOf{};
	UnsignedInt m_battlePlanParalyzeFrames = 0;
	float m_holdTheLineArmorDamageScalar = 1.0f;
	float m_searchAndDestroySightRangeScalar = 1.0f;
	float m_strategyCenterSearchAndDestroySightRangeScalar = 1.0f;
	bool m_strategyCenterSearchAndDestroyDetectsStealth = true;
	float m_strategyCenterHoldTheLineMaxHealthScalar = 1.0f;
	int m_strategyCenterHoldTheLineMaxHealthChangeType = 1;
	std::string m_visionObjectName;
	static void buildFieldParse(MultiIniFieldParse &p);
};

class BattlePlanUpdate : public UpdateModule, public SpecialPowerUpdateInterface
{
public:
	OBFME_MODULE_XFER(BattlePlanUpdate)
	BattlePlanUpdate(Thing *thing, const BattlePlanUpdateModuleData *data);
	static void registerClass(ModuleFactory &modules);
	void onObjectCreated() override;
	UpdateSleepTime update() override;
	void crc(StateHasher &hasher) const override;

	bool drivesSpecialPower(const SpecialPowerTemplate *t) const override;
	void initiateIntentToDoSpecialPower(const SpecialPowerTemplate *t, Object *target, const Coord3D *loc, unsigned options, int extra) override;
	bool isActive() const override { return m_status != BattlePlanTransition::Idle; }
	bool allowsSpecialPowerUse() const override { return !m_invalidSettings; }
	BattlePlanStatus getActiveBattlePlan() const { return m_status == BattlePlanTransition::Active ? m_planAffectingArmy : BattlePlanStatus::None; }
	BattlePlanStatus desiredPlan() const { return m_desiredPlan; }
	BattlePlanTransition transition() const { return m_status; }
	static std::string stopLine();

private:
	const BattlePlanUpdateModuleData *m_data;
	BattlePlanStatus m_currentPlan = BattlePlanStatus::None;
	BattlePlanStatus m_desiredPlan = BattlePlanStatus::None;
	BattlePlanStatus m_planAffectingArmy = BattlePlanStatus::None;
	BattlePlanTransition m_status = BattlePlanTransition::Idle;
	UnsignedInt m_nextReadyFrame = 0;
	bool m_invalidSettings = false;
	bool m_centeringTurret = false;
	BattlePlanBonuses m_bonuses;
	ObjectID m_visionObjectID = INVALID_ID;
};
