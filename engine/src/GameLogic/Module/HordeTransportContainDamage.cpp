// OpenBFME. GPL-3.0.
// See GameLogic/Module/HordeTransportContainDamage.h for the target facts.

#include "GameLogic/Module/HordeTransportContainDamage.h"

#include "Common/Thing/ModuleFactory.h"
#include "Common/Xfer.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"

#include <algorithm>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

void HordeTransportContainDamageModuleData::buildFieldParse(MultiIniFieldParse &)
{
}

HordeTransportContainDamage::HordeTransportContainDamage(Thing *thing, const HordeTransportContainDamageModuleData *data)
	: BehaviorModule(thing, data)
{
}

unsigned HordeTransportContainDamage::membersLost(unsigned count, unsigned slots, float before, float health, float maxHealth)
{
	if (count <= 1u || slots == 0u) // RW 0x8BF3C7, 0x8BF3DC
	{
		return 0u;
	}
	const float perMember = SimMath::pc24Div(maxHealth, SimMath::sseFromInt32((int)slots)); // RW 0x8BF3E7 .. 0x8BF3F2
	const float share = SimMath::pc24Div(1.0f, perMember);                                 // RW 0x8BF3F5
	const unsigned had = std::min((unsigned)SimMath::ftol2Low32(SimMath::pc24Mul(before, share)) + 1u, slots);
	const unsigned keeps = std::min((unsigned)SimMath::ftol2Low32(SimMath::pc24Mul(share, health)) + 1u, slots);
	if (count <= keeps) // RW 0x8BF419
	{
		return 0u;
	}
	const unsigned lost = had - keeps;
	return count - lost < keeps ? count - keeps : lost; // RW 0x8BF41D .. 0x8BF42B
}

// RW 0x8BF2BF
void HordeTransportContainDamage::onDamage(const DamageInfo &info)
{
	Object *obj = getObject();
	const BodyModuleInterface *body = obj->getBodyModule();
	ContainModuleInterface *contain = obj->getContain();
	const ContainModuleInterface::ContainedItemsList *riders = body && contain ? contain->getContainedItemsList() : nullptr;
	if (!riders)
	{
		return;
	}
	const float health = body->getHealth(), maxHealth = body->getMaxHealth();
	const float sum = SimMath::sseAdd(info.m_output.m_actualDamageClipped, health);
	const float before = maxHealth > sum ? sum : maxHealth; // RW 0x8BF308 .. 0x8BF312
	static const int horde = CombatNames::kindOf("HORDE");
	std::vector<ObjectID> dying;
	for (Object *rider : *riders)
	{
		ContainModuleInterface *inside = rider && rider->isKindOf((unsigned)horde) ? rider->getContain() : nullptr;
		const HordeContainInterface *h = inside ? inside->getHordeContainInterface() : nullptr;
		if (!h)
		{
			continue;
		}
		unsigned lost = membersLost(h->countWithEntering(), (unsigned)h->getSlotCapacity(), before, health, maxHealth);
		const ContainModuleInterface::ContainedItemsList *members = inside->getContainedItemsList();
		if (!members)
		{
			continue;
		}
		for (const Object *member : *members) // RW 0x8BF44C .. 0x8BF47F
		{
			if (lost == 0u)
			{
				break;
			}
			--lost;
			if (member)
			{
				dying.push_back(member->getID());
			}
		}
	}
	GameLogic &logic = obj->logic();
	for (ObjectID id : dying) // RW 0x8BF49A .. 0x8BF4BB
	{
		if (Object *member = logic.findObjectByID(id))
		{
			member->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
		}
	}
}

// RW 0x8C651D
void HordeTransportContainDamage::xfer(Xfer &x)
{
	XferVersion v{ 1, 1 };
	x.xferVersion(v);
	xferBehaviorModule(x);
}

void HordeTransportContainDamage::registerClass(ModuleFactory &modules)
{
	static const char kName[] = "HordeTransportContainDamage";
	modules.bindTypedData<HordeTransportContainDamageModuleData>(kName, MODULETYPE_BEHAVIOR);
	modules.bindModuleProc(kName, MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const auto *typed = dynamic_cast<const HordeTransportContainDamageModuleData *>(data);
		if (!typed)
		{
			throw std::logic_error(std::string(kName) + ": the module data is not typed");
		}
		return std::make_unique<HordeTransportContainDamage>(thing, typed);
	});
}
