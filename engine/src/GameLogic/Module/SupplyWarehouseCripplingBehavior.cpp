// OpenBFME. GPL-3.0.
// See GameLogic/Module/SupplyWarehouseCripplingBehavior.h for the target facts.

#include "GameLogic/Module/SupplyWarehouseCripplingBehavior.h"

#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/Xfer.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/DockUpdate.h"
#include "GameLogic/Object/Object.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

namespace
{
#define CB_OFF(member) (int)offsetof(SupplyWarehouseCripplingBehaviorModuleData, member)
// RW 0xC60420
const FieldParse kCripplingFieldParse[] = {
	{ "SelfHealSupression", INI::parseDurationUnsignedInt, nullptr, CB_OFF(m_selfHealSupression) },
	{ "SelfHealDelay", INI::parseDurationUnsignedInt, nullptr, CB_OFF(m_selfHealDelay) },
	{ "SelfHealAmount", INI::parseReal, nullptr, CB_OFF(m_selfHealAmount) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef CB_OFF
} // namespace

void SupplyWarehouseCripplingBehaviorModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kCripplingFieldParse);
}

// RW 0x886D08 (BFME2 0x883A8B)
SupplyWarehouseCripplingBehavior::SupplyWarehouseCripplingBehavior(Thing *thing, const SupplyWarehouseCripplingBehaviorModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
	if (Object *obj = getObject())
	{
		setWakeFrame(obj, UPDATE_SLEEP_FOREVER);
	}
}

// RW 0x886D8D (BFME2 0x883B10): any damage of any type, and the wake comes even at full health (the body already took the hit)
void SupplyWarehouseCripplingBehavior::onDamage(const DamageInfo &)
{
	Object *obj = getObject();
	const UnsignedInt now = obj->logic().getFrame();
	resetSelfHealSupression();
	setWakeFrame(obj, (UpdateSleepTime)(m_healingSupressedUntilFrame - now));
}

// RW 0x886C76 (BFME2 0x8839F9): only the step into and out of REALLYDAMAGED counts. A warehouse that goes from REALLYDAMAGED to RUBBLE opens its dock again,
// as in retail (the dock then refuses every docker because the object is dead)
void SupplyWarehouseCripplingBehavior::onBodyDamageStateChange(const DamageInfo *, BodyDamageType oldState, BodyDamageType newState)
{
	if (newState == BODY_REALLYDAMAGED)
	{
		setDockCrippled(true);
	}
	else if (oldState == BODY_REALLYDAMAGED)
	{
		setDockCrippled(false);
	}
}

// RW 0x886DBA (BFME2 0x883B3D)
UpdateSleepTime SupplyWarehouseCripplingBehavior::update()
{
	Object *obj = getObject();
	const UnsignedInt now = obj->logic().getFrame();
	m_nextHealingFrame = now + m_data->m_selfHealDelay;
	obj->attemptHealing(m_data->m_selfHealAmount, nullptr); // RW 0x690532
	const BodyModuleInterface *body = obj->getBodyModule(); // retail reads Object + 0x25C unchecked: an object without a body crashes there
	if (!body)
	{
		obj->logic().reportError("SupplyWarehouseCripplingBehavior: '" + obj->getTemplate()->getName() + "' has no body to heal");
		return UPDATE_SLEEP_FOREVER;
	}
	if (body->getHealth() == body->getMaxHealth()) // fucompi: exactly equal
	{
		return UPDATE_SLEEP_FOREVER;
	}
	return (UpdateSleepTime)(m_nextHealingFrame - now); // a SelfHealDelay of 0 returns 0, which the logic runs as the next frame
}

// RW 0x886E20 (BFME2 0x883BA3)
void SupplyWarehouseCripplingBehavior::resetSelfHealSupression()
{
	m_healingSupressedUntilFrame = getObject()->logic().getFrame() + m_data->m_selfHealSupression;
	m_nextHealingFrame = m_healingSupressedUntilFrame;
}

// RW 0x886E38 / 0x886E4A (BFME2 0x883BBB / 0x883BCD): the object's dock interface (RW 0x68C383), vslot 0x44
void SupplyWarehouseCripplingBehavior::setDockCrippled(bool setting)
{
	Object *obj = getObject();
	DockUpdateInterface *dock = obj->getDockUpdateInterface();
	if (!dock)
	{
		// retail calls through the null pointer (RW 0x886E3F): the module belongs on an object with a dock
		obj->logic().reportError("SupplyWarehouseCripplingBehavior: '" + obj->getTemplate()->getName() + "' has no dock module to cripple");
		return;
	}
	dock->setDockCrippled(setting);
}

void SupplyWarehouseCripplingBehavior::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	hasher.addU32(m_healingSupressedUntilFrame);
	hasher.addU32(m_nextHealingFrame);
}

// RW 0x886E5C (BFME2 0x883BDF). Version 2 is the native layout; version 1 the shell this module was before its port (UpdateModule and its update count),
// which keeps the sleep the shell saved and gets the constructor's frames
void SupplyWarehouseCripplingBehavior::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	xferUpdateModule(x);
	if (v.current < 2)
	{
		std::uint32_t shellCalls = 0; // UnportedUpdateModule::m_calls
		x.xferUnsignedInt(&shellCalls);
		m_healingSupressedUntilFrame = 0;
		m_nextHealingFrame = 0;
		return;
	}
	x.xferUnsignedInt(&m_healingSupressedUntilFrame);
	x.xferUnsignedInt(&m_nextHealingFrame);
}

// RW 0x6586CD
void SupplyWarehouseCripplingBehavior::registerClass(ModuleFactory &modules)
{
	modules.bindTypedData<SupplyWarehouseCripplingBehaviorModuleData>("SupplyWarehouseCripplingBehavior", MODULETYPE_BEHAVIOR);
	modules.bindModuleProc("SupplyWarehouseCripplingBehavior", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const SupplyWarehouseCripplingBehaviorModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("SupplyWarehouseCripplingBehavior: the module data is not typed");
			}
			return std::make_unique<SupplyWarehouseCripplingBehavior>(thing, typed);
		});
}
