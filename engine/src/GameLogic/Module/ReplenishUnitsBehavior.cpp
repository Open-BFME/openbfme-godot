// OpenBFME. GPL-3.0.
// See GameLogic/Module/ReplenishUnitsBehavior.h for the target facts and what is inference.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/ReplenishUnitsBehavior.h"

#include "Common/AsciiString.h"
#include "Common/INIException.h"
#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Xfer.h"
#include "GameClient/FXList.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/DetachableRiderUpdate.h"
#include "GameLogic/Module/EmotionModules.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/SnapshotXfer.h"
#include "GameLogic/System/InvisibilityManager.h"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace
{
typedef ReplenishUnitsBehaviorModuleData Data;

const char *const kFile = "ReplenishUnitsBehavior.cpp"; // RW 0xC60850 (the path ends with this name)
const unsigned kStatusRiderless = 39;                    // RW 0xD8AFF0[39] RIDERLESS (data + 0x148 bit 7)
const unsigned kStatusFleeOffMap = 0x32;                 // RW 0xD8AFF0[50] FLEE_OFF_MAP (RW 0x6267C7(0, 0x32))

// stop S-7640: the inferences of ReplenishUnitsBehavior.h's WHAT IS INFERENCE, noted when the enemy search runs
const char kStop[] = "[S-7640] ReplenishUnitsBehavior (RW 0x887616) searches for an enemy near; the visibility filter RW 0x660D71 is "
					 "EmotionModules::visibleToScans (S-1022's reading of RW 0x694CCC) and the Object + 0x458 bit 3 filter RW 0xC0F374 is left out (never set)";

// RW 0x73A302: an FXList name, "None" (any case) stores none; any other name must be in TheFXListStore
void parseFX(INI *ini, void *, void *store, const void *)
{
	const std::string name = ini->getNextToken();
	if (AsciiStringUtil::compareNoCase(name, "None") == 0)
	{
		static_cast<std::string *>(store)->clear();
		return;
	}
	if (!TheFXListStore)
	{
		throw INIException(3, "TheFXListStore==NULL");
	}
	TheFXListStore->parseFXListRef(name); // unknown: INIException 3
	*static_cast<std::string *>(store) = name;
}

// RW 0xC60940
const FieldParse kFields[] = {
	{ "StartsActive", INI::parseBool, nullptr, (int)offsetof(Data, m_startsActive) },
	{ "ReplenishDelay", INI::parseDurationUnsignedInt, nullptr, (int)offsetof(Data, m_replenishDelay) },
	{ "ReplenishRadius", INI::parseReal, nullptr, (int)offsetof(Data, m_replenishRadius) },
	{ "NoReplenishIfEnemyWithinRadius", INI::parseReal, nullptr, (int)offsetof(Data, m_enemyCheckRadius) },
	{ "ReplenishFXList", parseFX, nullptr, (int)offsetof(Data, m_replenishFX) },
	{ "ReplenishStatii", ParseObjectStatusMask, nullptr, (int)offsetof(Data, m_replenishStatii) }, // RW 0x7B1E5C
	{ "ReplenishHordeMembersOnly", INI::parseBool, nullptr, (int)offsetof(Data, m_hordeMembersOnly) },
	{ nullptr, nullptr, nullptr, 0 }
};

// RW 0x661317 (must = the data's statii, must not = FLEE_OFF_MAP): every bit of `must` set and no bit of `mustNot`, word by word
bool statusAllows(const ObjectStatusMaskType &status, const ObjectStatusMaskType &must)
{
	for (size_t i = 0; i < status.size(); ++i)
	{
		if ((status[i] & must[i]) != must[i])
		{
			return false;
		}
	}
	return !BitFlagsTest(status, kStatusFleeOffMap);
}
} // namespace

void ReplenishUnitsBehaviorModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kFields);         // RW 0x887824
	buildBaseFieldParse(p); // RW 0x8D26E0: RW 0xC76AD8 at offset 8
}

void ReplenishUnitsBehavior::registerModule(ModuleFactory &modules)
{
	static const char kName[] = "ReplenishUnitsBehavior";
	modules.bindTypedData<Data>(kName, MODULETYPE_BEHAVIOR);
	modules.bindModuleProc(kName, MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const Data *typed = dynamic_cast<const Data *>(data);
		if (!typed)
		{
			throw std::logic_error(std::string(kName) + ": the module data is not typed");
		}
		return std::make_unique<ReplenishUnitsBehavior>(thing, typed);
	});
}

// RW 0x8874B3
ReplenishUnitsBehavior::ReplenishUnitsBehavior(Thing *thing, const Data *data)
	: UpdateModule(thing, data)
	, UpgradeMux(thing ? thing->asObject() : nullptr, data)
	, m_data(data)
{
	Object *obj = getObject();
	if (data->m_startsActive) // + 0x158
	{
		giveSelfUpgrade(); // RW 0x855388
		// RW 0x887518 .. 0x887522: GameLogicRandomValue(1, ReplenishDelay), line 0x74
		const int first = obj->logic().random().getValue(1, (int)data->m_replenishDelay, kFile, 0x74);
		setWakeFrame(obj, UPDATE_SLEEP(first));
	}
	else
	{
		setWakeFrame(obj, UPDATE_SLEEP_FOREVER); // RW 0x88752D
	}
}

// RW 0x8554D6: 0x850C32(obj, 1)
void ReplenishUnitsBehavior::upgradeImplementation()
{
	setWakeFrame(getObject(), UPDATE_SLEEP(1));
}

// RW 0x887616
UpdateSleepTime ReplenishUnitsBehavior::update()
{
	Object *obj = getObject();
	if (!isAlreadyUpgraded() || obj->isEffectivelyDead()) // mux slot 0; Object + 0x458 bit 0
	{
		return UPDATE_SLEEP_FOREVER; // RW 0x887810
	}
	GameLogic &logic = obj->logic();
	const HordeContainInterface *horde = nullptr;
	if (m_data->m_hordeMembersOnly) // + 0x159
	{
		ContainModuleInterface *contain = obj->getContain(); // Object + 0x258
		horde = contain ? contain->getHordeContainInterface() : nullptr; // contain slot 0x7C
		if (!horde)
		{
			return UPDATE_SLEEP_FOREVER; // RW 0x88767B
		}
	}
	PartitionFilterFn alive([](Object &o) { return !o.isEffectivelyDead(); }); // RW 0xC10E20
	bool enemyNear = false;
	// RW 0x887681 .. 0x887694: ucomiss with 0.0 (RW 0xC1B594); equal skips the search, unordered (NaN) searches
	const float enemyRadius = m_data->m_enemyCheckRadius;
	if (!(enemyRadius == 0.0f))
	{
		logic.noteStop(kStop);
		const Player *player = obj->getControllingPlayer(); // RW 0x660D2C(object, 0)
		PartitionFilterFn enemies([&](Object &o) { return obj->getRelationship(o) == ENEMIES; }); // RW 0xC11DC0(object, 1, 0) -> RW 0x660B85 / 0x68D7AB
		PartitionFilterFn visible([player](Object &o) {
			// RW 0x660D71: visible (S-1022's reading), or a computer player and the candidate is firing (RW 0x68C89B)
			bool v = EmotionModules::visibleToScans(o);
			if (!v && player && player->getPlayerType() == PLAYER_COMPUTER && InvisibilityManager::isFiring(o))
			{
				v = true;
			}
			return v;
		});
		enemyNear = logic.partition().getClosestObject(*obj->getPosition(), enemyRadius, FROM_CENTER_2D, { &enemies, &alive, &visible }) != nullptr; // RW 0x887711
	}
	if (!enemyNear)
	{
		const Player *owner = obj->getControllingPlayer(); // RW 0x68B678
		PartitionFilterFn own([owner](Object &o) { return o.getControllingPlayer() == owner; }); // RW 0xC10E14 -> RW 0x660AFE
		PartitionFilterFn statii([this](Object &o) { return statusAllows(o.getStatusBits(), m_data->m_replenishStatii); }); // RW 0x76A28D -> RW 0x66146A
		PartitionFilterFn member([horde](Object &o) { return !horde || horde->isMemberOrEntering(o); }); // RW 0xC60804 -> RW 0x660C4B / horde slot 0x18
		Object *target = logic.partition().getClosestObject(*obj->getPosition(), m_data->m_replenishRadius, FROM_CENTER_2D, { &own, &statii, &alive, &member }); // RW 0x8877DB
		if (target)
		{
			replenish(*target); // RW 0x887803
		}
	}
	return UPDATE_SLEEP((int)m_data->m_replenishDelay); // RW 0x887808: + 0x154
}

// RW 0x887569
void ReplenishUnitsBehavior::replenish(Object &target)
{
	GameLogic &logic = getObject()->logic();
	++m_replenished;
	if (!m_data->m_replenishFX.empty()) // + 0x140
	{
		logic.fxEvents().emit(FXEventLog::objectEvent(FXEvent::OBJECT_FX, "ReplenishUnitsBehavior", logic.getFrame(), m_data->m_replenishFX, target)); // RW 0x4B1B5A(fx, target, 0)
	}
	if (BitFlagsTest(m_data->m_replenishStatii, kStatusRiderless)) // RW 0x88758F: data + 0x148 bit 7
	{
		if (DetachableRiderUpdate *rider = dynamic_cast<DetachableRiderUpdate *>(target.findModule("DetachableRiderUpdate"))) // RW 0x68BDA5
		{
			rider->restoreRider(); // RW 0x8B29B8
		}
	}
}

void ReplenishUnitsBehavior::crc(StateHasher &hasher) const
{
	UpdateModule::crc(hasher);
	crcMux(hasher);
	hasher.addU64(m_replenished);
}

// RW 0x8875F1's fields (OpenBFME native snapshot, S-4190): version 2 is the port's block (UpdateModule RW 0x850C60, the mux RW 0x8D27E8, the replenish
// count). Version 1 is the block an OpenBFME build wrote while the class was an unported shell (UnportedUpdateModule::xfer: the UpdateModule block, asleep
// for good, and the shell's call count, a report counter that is dropped): such a module keeps the shell's sleep and its mux is not executed
void ReplenishUnitsBehavior::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	xferUpdateModule(x);
	if (v.current < 2)
	{
		std::uint32_t shellCalls = 0; // UnportedUpdateModule::m_calls
		x.xferUnsignedInt(&shellCalls);
		setUpgradeExecuted(false);
		m_replenished = 0;
		return;
	}
	xferMux(x);
	SnapshotXfer::u64(x, m_replenished);
}
