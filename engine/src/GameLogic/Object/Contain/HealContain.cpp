// OpenBFME. GPL-3.0.
// Derived from Command & Conquer Generals Zero Hour, (c) 2001-2003 Electronic Arts Inc., GPL-3.0 (HealContain.cpp).
// See GameLogic/Object/Contain/HealContain.h for the target facts.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Object/Contain/HealContain.h"

#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/TransportContainBehavior.h" // DieMuxContainFieldParse
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <vector>

namespace
{
const FieldParse kHealContainParse[] = { // RW 0xC5A3A4 (BFME2 0xC43D24)
	{ "TimeForFullHeal", INI::parseDurationUnsignedInt, nullptr, 0 },
	{ nullptr, nullptr, nullptr, 0 }
};
} // namespace

void HealContainModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	OpenContainModuleData::buildFieldParse(p, (unsigned)offsetof(HealContainModuleData, m_open));
	p.add(DieMuxContainFieldParse(), (unsigned)offsetof(HealContainModuleData, m_dieMux));
	p.add(kHealContainParse, (unsigned)offsetof(HealContainModuleData, m_framesForFullHeal));
}

HealContain::HealContain(Thing *thing, const HealContainModuleData *data)
	: OpenContain(thing, data, data->m_open, data->m_dieMux)
	, m_data(data)
{
}

bool HealContain::doHeal(Object &obj, unsigned framesForFullHeal)
{
	BodyModuleInterface *body = obj.getBodyModule();
	if (!body)
	{
		return false; // retail reads the body without a test
	}
	DamageInfo info;
	info.m_input.m_damageType = DAMAGE_HEALING;
	info.m_input.m_deathType = DEATH_NONE;
	info.m_input.m_sourceID = getObject()->getID();
	const bool done = getObject()->logic().getFrame() - obj.getContainedFrame() >= framesForFullHeal; // RW 0x869D30: unsigned
	info.m_input.m_amount = done ? body->getMaxHealth()
	                             : SimMath::fstpDword(SimMath::pc24DivW((double)body->getMaxHealth(), SimMath::fildU32(framesForFullHeal))); // RW 0x869D53 .. 0x869D66
	body->attemptHealing(info);
	return done;
}

UpdateSleepTime HealContain::update()
{
	OpenContain::update();
	const std::vector<Object *> riders(m_contained.begin(), m_contained.end()); // RW 0x869DA5: a copy of the list
	for (Object *rider : riders)
	{
		if (doHeal(*rider, m_data->m_framesForFullHeal))
		{
			const int door = reserveDoorForExit(*rider);
			if (door != -1) // DOOR_NONE_AVAILABLE
			{
				exitObjectViaDoor(rider, door);
			}
		}
	}
	return UPDATE_SLEEP_NONE;
}

// RW 0x869CCC (BFME2 0x866BE9): its version, then OpenContain's; the module has no state of its own
void HealContain::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	OpenContain::xfer(x);
}

void HealContain::registerClass(ModuleFactory &factory)
{
	factory.bindTypedData<HealContainModuleData>("HealContain", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("HealContain", MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const auto *typed = dynamic_cast<const HealContainModuleData *>(data);
		if (!typed)
		{
			throw std::logic_error("HealContain: the module data is not typed");
		}
		return std::make_unique<HealContain>(thing, typed);
	});
}
