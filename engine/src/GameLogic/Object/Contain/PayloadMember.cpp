// OpenBFME. GPL-3.0.
// See GameLogic/Object/Contain/PayloadMember.h.

#include "GameLogic/Object/Contain/PayloadMember.h"

#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Object/Object.h"

ObjectStatusMaskType PayloadMember::initialStatus(GameLogic &logic, ContainModuleInterface &contain, const ThingTemplate &t)
{
	static const int kHero = ObjectTemplateInfoBuilder::kindOfIndex("HERO");       // RW 0x86A137: template + 0x113 bit 2
	static const int kMonster = ObjectTemplateInfoBuilder::kindOfIndex("MONSTER"); // RW 0x86A140: template + 0x109 bit 2
	ObjectStatusMaskType status{};
	if (contain.getHordeContainInterface() && logic.settings().forceHordesToLowLOD)
	{
		const auto &kindOf = logic.templateInfo(t.getFinalOverride()).kindOf;
		if (!MaskTest(kindOf, (unsigned)kHero) && !MaskTest(kindOf, (unsigned)kMonster))
		{
			MaskSet(status, OBJECT_STATUS_CREATE_DRAWABLE_WITH_LOW_DETAIL, true);
		}
	}
	return status;
}

void PayloadMember::shareIndestructible(const Object &container, Object &member)
{
	const BodyModuleInterface *body = container.getBodyModule();
	if (body && body->isIndestructible() && member.getBodyModule())
	{
		member.getBodyModule()->setIndestructible(true);
	}
}
