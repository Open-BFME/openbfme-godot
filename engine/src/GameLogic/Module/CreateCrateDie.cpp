// OpenBFME. GPL-3.0. CreateCrateDie create/die and CrateData parse: RW 0x008887D6 / 0x00888A24 / 0x0075EC76; BFME2 0x00885565 / 0x008857B3 / 0x0075CFEA.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Module/CreateCrateDie.h"

#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/CrateSystem.h"
#include "GameLogic/FindPositionAround.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"
#include "GameLogic/SnapshotXfer.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <stdexcept>

namespace
{
#define CC_OFF(member) (int)offsetof(CreateCrateDieModuleData, member)
const FieldParse kFields[] = {
	{ "DeathTypes", ParseDeathTypeFlags, nullptr, CC_OFF(m_dieMux.m_deathTypes) },
	{ "ExemptStatus", ParseObjectStatusMask, nullptr, CC_OFF(m_dieMux.m_exemptStatus) },
	{ "RequiredStatus", ParseObjectStatusMask, nullptr, CC_OFF(m_dieMux.m_requiredStatus) },
	{ "DamageAmountRequired", INI::parseReal, nullptr, CC_OFF(m_dieMux.m_damageAmountRequired) },
	{ "MinKillerAngle", INI::parseAngleReal, nullptr, CC_OFF(m_dieMux.m_minKillerAngle) },
	{ "MaxKillerAngle", INI::parseAngleReal, nullptr, CC_OFF(m_dieMux.m_maxKillerAngle) },
	{ "CrateData", [](INI *ini, void *, void *store, const void *) {
		static_cast<std::vector<std::string> *>(store)->push_back(ini->getNextToken());
	}, nullptr, CC_OFF(m_crateNames) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef CC_OFF

bool maskHasAny(const KindOfMaskType &mask)
{
	return std::any_of(mask.begin(), mask.end(), [](std::uint32_t word) { return word != 0; });
}

bool matchesAllKinds(const KindOfMaskType &actual, const KindOfMaskType &mask)
{
	for (size_t i = 0; i < mask.size(); ++i)
	{
		if ((actual[i] & mask[i]) != mask[i])
		{
			return false;
		}
	}
	return true;
}
}

void CreateCrateDieModuleData::buildFieldParse(MultiIniFieldParse &parse)
{
	parse.add(kFields);
}

void CreateCrateDie::onDie(const Event &event)
{
	Object *object = getObject();
	if (!object || !m_data->m_dieMux.isDieApplicable(*object, event))
	{
		return;
	}
	GameLogic &logic = object->logic();
	Object *killer = logic.findObjectByID(event.sourceId);
	if (killer && killer->getRelationship(*object) == ALLIES)
	{
		return;
	}

	// RW 0x00888A24..0x00888B62 / BFME2 0x008857B3..0x008858EE (and createCrate RW 0x008887D6 / BFME2 0x00885565):
	// both retail editions parse CrateData::VeterancyLevel (+0x18) for INI compatibility but intentionally never read
	// veterancyLevel in onDie() or createCrate(); only creationChance, killedByType, killerScience, possibleCrates and
	// ownedByMaker are checked/applied.
	for (const std::string &crateDataName : m_data->m_crateNames)
	{
		const CrateTemplateData *crateData = logic.things().crates().find(crateDataName);
		if (!crateData)
		{
			// RW 0x00888A95..0x00888A9E / BFME2 0x008857C4..0x008857CD skips missing CrateData; surface a named diagnostic (REVIEW rule 2).
			logic.reportError("CreateCrateDie: unknown CrateData '" + crateDataName + "'");
			continue;
		}
		if (!(logic.random().getValueReal(0.0f, 1.0f, "CreateCrateDie.cpp", 112) < crateData->creationChance))
		{
			continue;
		}
		if (maskHasAny(crateData->killedByType) &&
		    (!killer || !matchesAllKinds(logic.templateInfo(killer->getTemplate()).kindOf, crateData->killedByType)))
		{
			continue;
		}
		if (crateData->killerScience >= 0)
		{
			const Player *killerPlayer = killer ? killer->getControllingPlayer() : nullptr;
			if (!killerPlayer || !killerPlayer->hasScience((ScienceType)crateData->killerScience))
			{
				continue;
			}
		}

		// RW 0x008887F0..0x00888855 (createCrate RW 0x008887D6 / BFME2 0x00885565): retail draws unnormalized [0.0f, 1.0f]
		// and accumulates entry chances verbatim (newCrateTemplate RW 0x0075EBB8 copies DefaultCrate, which has no CrateObject
		// entries in retail Crate.ini).
		const float pick = logic.random().getValueReal(0.0f, 1.0f, "CreateCrateDie.cpp", 167);
		float runningTotal = 0.0f;
		const std::string *crateName = nullptr;
		for (const CrateCreationEntry &entry : crateData->possibleCrates)
		{
			runningTotal = SimMath::addf32(runningTotal, entry.chance);
			if (runningTotal > pick)
			{
				crateName = &entry.crateName;
				break;
			}
		}
		if (!crateName)
		{
			continue;
		}
		const ThingTemplate *crateTemplate = logic.things().findTemplate(*crateName);
		if (!crateTemplate)
		{
			// RW 0x0088886D..0x00888877 returns nullptr on an unknown crate ThingTemplate; surface a named diagnostic (REVIEW rule 2).
			logic.reportError("CreateCrateDie: unknown CrateObject template '" + *crateName + "'");
			continue;
		}

		const Coord3D center = *object->getPosition();
		Coord3D creationPoint{};
		AIWorld *world = logic.aiWorld();
		if (!world)
		{
			logic.reportError("CreateCrateDie cannot resolve its maker's pathfinding layer without an AI world");
			continue;
		}
		const PathfindLayerEnum objectLayer = world->adapterFor(*object).getLayer();
		bool found = objectLayer != LAYER_GROUND;
		if (found)
		{
			creationPoint = center;
		}
		else
		{
			FindPositionOptions options;
			options.minRadius = 0.0f;
			options.maxRadius = 5.0f;
			options.relationshipObject = object;
			options.flags = FPF_IGNORE_ALLY_OR_NEUTRAL_UNITS;
			found = FindPosition::findPositionAround(logic, center, options, creationPoint);
			if (!found)
			{
				options.maxRadius = 125.0f;
				options.relationshipObject = nullptr;
				options.flags = FPF_NONE;
				found = FindPosition::findPositionAround(logic, center, options, creationPoint);
			}
		}
		if (!found)
		{
			continue;
		}

		// RW 0x00888959..0x0088895D (createCrate RW 0x008887D6 / BFME2 0x00885565): retail passes NULL team to ThingFactory::newObject,
		// then assigns the maker's controlling player's default team afterwards in onDie if ownedByMaker is set.
		Object *crate = logic.things().newObject(logic, crateTemplate, nullptr, ObjectStatusMaskType{});
		if (!crate)
		{
			continue;
		}
		crate->setPosition(&creationPoint);
		crate->setOrientation(logic.random().getValueReal(0.0f, 6.2831855f, "CreateCrateDie.cpp", 226));
		logic.noteStop("[S-7796] CreateCrateDie: the crate terrain decal has no presentation hook");
		world->adapterFor(*crate).setLayer(objectLayer);
		if (crateData->ownedByMaker)
		{
			// RW 0x00888AFF..0x00888B16 / BFME2 0x0088588E..0x008858A5: retail calls crate->setTeam(maker->getDefaultTeam())
			// (player + 0x30C in RotWK, + 0x2EC in BFME2) after createCrate returns.
			const Player *maker = object->getControllingPlayer();
			if (maker)
			{
				crate->setTeam(maker->getDefaultTeam());
			}
		}
		if (killer)
		{
			const Player *killerPlayer = killer->getControllingPlayer();
			AIUpdateInterface *ai = killer->getAIUpdateInterface();
			if (killerPlayer && killerPlayer->getPlayerType() == PLAYER_COMPUTER && ai)
			{
				// S-1188 covers the AI's retained target for newly created crates.
				logic.noteStop("[S-1188] CreateCrateDie: AI crate notifications are not retained by the current AI state machine");
			}
		}
	}
}

void CreateCrateDie::crc(StateHasher &hasher) const
{
	BehaviorModule::crc(hasher);
}

void CreateCrateDie::xfer(Xfer &x)
{
	// Saves the die module's inherited object state; module fields are template data.
	SnapshotXfer::version(x, 1, 1);
	xferBehaviorModule(x);
}

void CreateCrateDie::registerClass(ModuleFactory &factory)
{
	factory.bindTypedData<CreateCrateDieModuleData>("CreateCrateDie", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("CreateCrateDie", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const CreateCrateDieModuleData *>(data);
			if (!typed) throw std::logic_error("CreateCrateDie: the module data is not typed");
			return std::make_unique<CreateCrateDie>(thing, typed);
		});
}
