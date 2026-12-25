// OpenBFME. GPL-3.0.
// See GameLogic/Module/ReplaceObjectUpdate.h for the target facts and the addresses.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/ReplaceObjectUpdate.h"

#include "Common/PlayerList.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Xfer.h"
#include "GameLogic/Construction.h"
#include "GameLogic/Damage.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/ObjectFilterMatch.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <utility>

namespace
{
using Data = ReplaceObjectUpdateModuleData;

const FieldParse kEntryFields[] = {
	{ "TargetObjectFilter", ParseObjectFilter, nullptr, (int)offsetof(Data::Entry, targetFilter) },
	{ "ReplacementObjectName", INI::parseAsciiStringVectorAppend, nullptr, (int)offsetof(Data::Entry, replacements) },
	{ nullptr, nullptr, nullptr, 0 }
};

// RW 0x8B6C74 / BFME2 0x8B2B64
void parseReplaceObject(INI *ini, void *instance, void *, const void *)
{
	Data::Entry entry;
	MultiIniFieldParse p;
	p.add(kEntryFields);
	ini->initFromINIMulti(&entry, p);
	static_cast<Data *>(instance)->m_entries.push_back(std::move(entry));
}

const FieldParse kFields[] = {
	{ "ReplaceObject", parseReplaceObject, nullptr, 0 },
	{ "ReplaceRadius", INI::parseReal, nullptr, (int)offsetof(Data, m_replaceRadius) },
	{ "ReplaceFX", INI::parseAsciiString, nullptr, (int)offsetof(Data, m_replaceFX) },
	{ "Scatter", INI::parseBool, nullptr, (int)offsetof(Data, m_scatter) },
	{ nullptr, nullptr, nullptr, 0 }
};
} // namespace

void ReplaceObjectUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	SpecialAbilityUpdateModuleData::buildFieldParse(p);
	p.add(kFields);
}

// RW 0x8B6E38 / BFME2 0x8B2D28
void ReplaceObjectUpdate::triggerAbilityEffect()
{
	SpecialAbilityUpdate::triggerAbilityEffect(); // RW 0x853EDF
	Object *source = getObject();
	GameLogic &logic = source->logic();
	for (const Data::Entry &entry : m_replaceData->m_entries)
	{
		const Player *owner = source->getControllingPlayer(); // RW 0x68B678
		PartitionFilterFn filter([&](Object &o) {
			return &o != source && !o.isEffectivelyDead() && ObjectFilterMatch::allows(logic, entry.targetFilter, o, owner);
		});
		const auto hits = logic.partition().iterateObjectsInRange(m_targetPos, m_replaceData->m_replaceRadius, FROM_CENTER_2D, { &filter }, ITER_FASTEST);
		for (const PartitionHit &hit : hits)
		{
			if (Object *container = hit.object->getContainedBy()) // RW 0x8B6F0E .. 0x8B6F1F
			{
				if (!container->getContain() || !container->getContain()->getHordeContainInterface())
				{
					continue;
				}
			}
			replaceObject(*hit.object, entry);
		}
	}
}

// RW 0x8B6D10 / BFME2 0x8B2C00
void ReplaceObjectUpdate::replaceObject(Object &victim, const Data::Entry &entry)
{
	Object *source = getObject();
	GameLogic &logic = source->logic();
	if (entry.replacements.empty())
	{
		throw std::logic_error("ReplaceObjectUpdate: a ReplaceObject block has no ReplacementObjectName (RW 0x8B6BC4 reads past the empty list)");
	}
	const int index = logic.random().getValue(0, (int)entry.replacements.size() - 1, "ReplaceObjectUpdate.cpp", 0x47); // RW 0x8B6BA2
	// RW 0x8B6D2A: a name no INI defines (Word of Poultry's Racoon_Replacement) finds no template and nothing is built; the victim goes all the same
	if (const ThingTemplate *what = logic.things().findTemplate(entry.replacements[(size_t)index]))
	{
		Player *neutral = logic.players().getNeutralPlayer(); // PlayerList + 0x18
		if (!neutral)
		{
			throw std::logic_error("ReplaceObjectUpdate: the game has no neutral player");
		}
		if (Object *created = Construction::buildObjectNow(logic, source, *what, *victim.getPosition(), victim.getOrientation(), *neutral))
		{
			if (FXEventLog::isFXName(m_replaceData->m_replaceFX)) // RW 0x4B1B5A
			{
				logic.fxEvents().emit(FXEventLog::objectEvent(FXEvent::OBJECT_FX, "ReplaceObjectUpdate ReplaceFX", logic.getFrame(), m_replaceData->m_replaceFX, *created));
			}
			AIUpdateInterface *ai = created->getAIUpdateInterface();
			if (m_replaceData->m_scatter && ai) // RW 0x8B6D78 .. 0x8B6D96
			{
				ai->aiFleeFromObject(source, CMD_FROM_AI);
			}
		}
	}
	// RW 0x8B6B65 / BFME2 0x8B2A60
	DamageInfo damage;
	damage.m_input.m_sourceID = source->getID();
	damage.m_input.m_kill = true;
	victim.attemptDamage(damage);
	logic.destroyObject(&victim);
}

// RW 0x8B6AE3 / BFME2 0x8B29DE: no state beyond SpecialAbilityUpdate's. OpenBFME version 2 is that layout. Version 1 is the block of the unported shell
// (UnportedUpdateModule::xfer: the UpdateModule block and the shell's call count, read and dropped) in saves made before the port: no ability had begun, so
// SpecialAbilityUpdate's fields take their constructor's values.
void ReplaceObjectUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	if (v.current < 2)
	{
		xferUpdateModule(x);
		std::uint32_t legacyCalls = 0; // UnportedUpdateModule::m_calls
		x.xferUnsignedInt(&legacyCalls);
		m_triggerCount = 0;
		m_packFramesLeft = 0;
		m_effectExpiry = 0;
		m_packingState = 0;
		m_prepFrames = 0;
		m_targetID = INVALID_ID;
		m_targetPos = Coord3D{};
		m_lastTargetPos = Coord3D{};
		m_extra = 0;
		m_persistentLeft = 0;
		m_options = 0;
		m_captureAccumulator = 0.0f;
		m_active = false;
		m_approachCounter = 0;
		m_keepActive = false;
		m_noTarget = false;
		m_facingIssued = false;
		m_facingDone = false;
		m_withinRange = false;
		m_chargeSpeed = false;
		m_chargeMove = false;
		m_customAnimFrame = 0;
		m_abilitiesTriggered = 0;
		m_captures = 0;
		m_unported = 0;
		return;
	}
	SpecialAbilityUpdate::xfer(x);
}

void ReplaceObjectUpdate::registerClass(ModuleFactory &factory)
{
	static const char kName[] = "ReplaceObjectUpdate";
	factory.bindTypedData<Data>(kName, MODULETYPE_BEHAVIOR);
	factory.bindModuleProc(kName, MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const Data *typed = dynamic_cast<const Data *>(data);
		if (!typed)
		{
			throw std::logic_error("ReplaceObjectUpdate: the module data is not typed (ReplaceObjectUpdateModuleData)");
		}
		return std::make_unique<ReplaceObjectUpdate>(thing, typed);
	});
}
