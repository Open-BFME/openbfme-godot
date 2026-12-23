// OpenBFME. GPL-3.0.
// See GameLogic/Module/UnitCrateCollide.h for target facts (RotWK 2.01) and donor facts (BFME2 1.06 / Zero Hour).

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/UnitCrateCollide.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/Player.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingFactory.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object/Object.h"

#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
#define UCC_OFF(m) (int)offsetof(UnitCrateCollideModuleData, m)
const FieldParse kUnitCrateCollideParse[] = { // RW 0xC05E4C
	{ "UnitCount", INI::parseUnsignedInt, nullptr, UCC_OFF(m_unitCount) },
	{ "UnitName", INI::parseAsciiString, nullptr, UCC_OFF(m_unitName) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef UCC_OFF
} // namespace

void UnitCrateCollideModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	CrateCollideModuleData::buildFieldParse(p);
	p.add(kUnitCrateCollideParse);
}

bool UnitCrateCollide::executeCrateBehavior(Object &other)
{
	// BFME2 0x004BCCBD (UnitCrateCollide.cpp)
	GameLogic &logic = other.logic();
	const ThingTemplate *unitType = logic.things().findTemplate(m_unitData->m_unitName);
	if (!unitType)
	{
		return false;
	}
	Player *owner = other.getControllingPlayer();
	Team *creationTeam = owner ? owner->getDefaultTeam() : other.getTeam();
	const Coord3D spawnPos = *other.getPosition();
	const float orientation = other.getOrientation();

	for (UnsignedInt remaining = m_unitData->m_unitCount; remaining > 0; --remaining)
	{
		if (Object *newObj = logic.newObject(unitType, creationTeam, ObjectStatusMaskType{}))
		{
			newObj->setOrientation(orientation);
			newObj->setPosition(&spawnPos);
		}
	}
	return true;
}

void UnitCrateCollide::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	xferCrateCollide(x);
}

void UnitCrateCollide::registerClass(ModuleFactory &factory)
{
	// RW 0x65B017 / create RW 0x650FAC / createData RW 0x655866
	factory.bindTypedData<UnitCrateCollideModuleData>("UnitCrateCollide", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("UnitCrateCollide", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const UnitCrateCollideModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("UnitCrateCollide: the module data is not typed");
			}
			return std::make_unique<UnitCrateCollide>(thing, typed);
		});
}
