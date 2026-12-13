// OpenBFME. GPL-3.0. See CombineHordeSpecialPower.h (lane COMBINE-1).
#include "GameLogic/Module/CombineHordeSpecialPower.h"

#include "Common/INI.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/AI/AICommandSink.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
#define CH_OFF(member) (int)offsetof(CombineHordeSpecialPowerModuleData, member)
const FieldParse kCombineHordeFieldParse[] = {
	{ "ScanRange", INI::parseReal, nullptr, CH_OFF(m_scanRange) }, // RW 0x42ED00, + 0x7C
	{ nullptr, nullptr, nullptr, 0 }
};
#undef CH_OFF

// RW 0x68C866: the object's contain (Object + 0x258), its horde interface (contain slot 0x7C)
HordeContain *hordeContainOf(Object &obj)
{
	ContainModuleInterface *contain = obj.getContain();
	return contain ? dynamic_cast<HordeContain *>(contain->getHordeContainInterface()) : nullptr;
}
} // namespace

void CombineHordeSpecialPowerModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	SpecialPowerModuleData::buildFieldParse(p);
	p.add(kCombineHordeFieldParse);
}

// RW 0x8CCCB4
void CombineHordeSpecialPower::doSpecialPower(unsigned)
{
	Object *obj = getObject();
	if (obj->getDisabledMask() != DISABLEDMASK_NONE) // RW 0x8CCCCE: Object + 0x1C8, RW 0x9325B4
	{
		return;
	}
	startPowerRecharge(1.0f); // RW 0x8CCCE6: special power interface slot 0x3C
	GameLogic &logic = obj->logic();
	const Player *player = obj->getControllingPlayer(); // RW 0x8CCD2D (RW 0x68B678)
	static const int kHorde = CombatNames::kindOf("HORDE");
	PartitionFilterFn samePlayer([player](Object &o) { return o.getControllingPlayer() == player; }); // RW 0xC10E38 (allow RW 0x66107F: equal == true)
	PartitionFilterFn alive([](Object &o) { return !o.isEffectivelyDead(); });                      // RW 0xC10E20
	PartitionFilterFn horde([](Object &o) { return o.isKindOf((unsigned)kHorde); });                // RW 0x797E8D (the KindOf mask with HORDE)
	// RW 0xC0F374 (Object + 0x458 bit 3 equal to the source's) passes every object here: the port never sets that bit (see the header)
	const PartitionHits hits = logic.partition().iterateObjectsInRange(*obj->getPosition(), m_data->m_scanRange, FROM_CENTER_2D,
		{ &samePlayer, &alive, &horde }, ITER_SORTED_NEAR_TO_FAR); // RW 0x8CCD81: RW 0xA39340(pos + 0x38, + 0x7C, 0, filters, 1)
	for (const PartitionHit &hit : hits)
	{
		HordeContain *contain = hit.object ? hordeContainOf(*hit.object) : nullptr; // RW 0x8CCD9F
		if (!contain || !contain->canCombineWith(obj))                            // RW 0x8CCDAD: slot 0x70 (RW 0x871D41)
		{
			continue;
		}
		// RW 0x8CCDC4 .. 0x8CCDD0: Object + 0x260 (the AI, read without a test) + 0x20, aiCombine(hit, CMD_FROM_AI); the port tests it
		if (AIUpdateInterface *ai = obj->getAIUpdateInterface())
		{
			ai->aiCombine(hit.object, CMD_FROM_AI);
		}
		break;
	}
}

// Version 2 is the native layout (SpecialPowerModule::xfer; retail's class has no xfer of its own).
// Version 1 is the pre-port UnportedBehaviorModule shell (BehaviorModule::xfer only, no UpdateModule / m_calls),
// which resets SpecialPowerModule fields to defaults.
void CombineHordeSpecialPower::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferBehaviorModule(x);
		resetSpecialPowerModule();
		return;
	}
	SpecialPowerModule::xfer(x);
}

void CombineHordeSpecialPower::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<CombineHordeSpecialPowerModuleData>("CombineHordeSpecialPower", MODULETYPE_BEHAVIOR); // RW 0x65258E
	modules.bindModuleProc("CombineHordeSpecialPower", MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const CombineHordeSpecialPowerModuleData *typed = dynamic_cast<const CombineHordeSpecialPowerModuleData *>(data);
		if (!typed)
		{
			throw std::logic_error("CombineHordeSpecialPower: the module data is not typed (CombineHordeSpecialPowerModuleData)");
		}
		return std::make_unique<CombineHordeSpecialPower>(thing, typed); // RW 0x652556
	});
}
