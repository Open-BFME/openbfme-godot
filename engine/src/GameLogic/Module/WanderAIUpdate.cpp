// OpenBFME. GPL-3.0.
// See GameLogic/Module/WanderAIUpdate.h for the target facts.

#include "GameLogic/Module/WanderAIUpdate.h"

#include "Common/ModelState.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Xfer.h"
#include "GameLogic/AI/AIClosestEnemy.h"
#include "GameLogic/AI/AIXfer.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/RawModuleFields.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/PartitionManager.h"
#include "GameLogic/SimMath.h"

#include <memory>
#include <stdexcept>

namespace
{
// RW 0x869F22 (shared with TransportContain): "ModelConditionState <name>", the separators a space, a tab and a colon; the name is looked up in the model
// condition names (RW 0x4B3B5B: -1 when unknown, so no gate)
int parseConditionForEntry(const std::string &value)
{
	static const char kSeparators[] = " \t:";
	const auto token = [&value](size_t &at) {
		const size_t begin = value.find_first_not_of(kSeparators, at);
		if (begin == std::string::npos)
		{
			at = begin;
			return std::string();
		}
		at = value.find_first_of(kSeparators, begin);
		return value.substr(begin, at == std::string::npos ? at : at - begin);
	};
	size_t at = 0;
	const std::string tag = token(at);
	if (tag != "ModelConditionState") // RW 0xC5A644
	{
		throw std::logic_error("WanderAIUpdate: ConditionForEntry expects 'ModelConditionState <name>', got '" + tag + "'");
	}
	return ModelCondition::indexOf(at == std::string::npos ? std::string() : token(at));
}
} // namespace

// RW 0x8AC9F5 (BFME2 0x8A931F)
WanderAIUpdate::WanderAIUpdate(Thing *thing, const ModuleData *data)
	: AIUpdateInterface(thing, data)
{
	const RawModuleFields fields(data, "WanderAIUpdate");
	m_wildBeast = fields.boolean("WildBeast", m_wildBeast);
	m_selectable = fields.boolean("Selectable", m_selectable);
	m_wanderDistance = fields.unsignedInteger("WanderDistance", m_wanderDistance);
	std::string condition;
	if (fields.text("ConditionForEntry", condition))
	{
		m_conditionForEntry = parseConditionForEntry(condition);
	}
}

// the closest object within the vision range (RW 0x68E43B) from centre to centre, the filters in retail's order. There is no relationship test: the beast takes
// anything, and the attack order itself refuses what it may not attack
Object *WanderAIUpdate::closestPrey()
{
	Object &me = *getObject();
	static const int oclBit = CombatNames::kindOf("OCL_BIT"); // KindOf 122 (template + 0x114 bit 26) in both games
	PartitionFilterFn buildings([&me](Object &o) { return AI::allowsBuildingTarget(me, o); });           // RW 0x660EC6, allow RW 0x661869
	PartitionFilterFn notOclBit([](Object &o) { return !o.isKindOf((unsigned)oclBit); });             // RW 0xC6A828, allow RW 0x6614BC (BFME2 0x661C72)
	PartitionFilterFn alive([](Object &o) { return !o.isEffectivelyDead(); });                       // RW 0xC10E20
	PartitionFilterFn seen([&me](Object &o) { return AI::allowsStealthTarget(me, o); });                 // RW 0x660D2C
	PartitionFilterFn notMe([&me](Object &o) { return &o != &me; });                                 // RW 0xC1D660, allow RW 0x661220
	return me.logic().partition().getClosestObject(*me.getPosition(), objectVisionRange(), FROM_CENTER_2D, { &buildings, &notOclBit, &alive, &seen, &notMe }); // RW 0xA39090
}

// RW 0x8ACAFA (BFME2 0x8A9424)
UpdateSleepTime WanderAIUpdate::update()
{
	AIUpdateInterface::update(); // RW 0x66E58F, its sleep ignored
	Object &me = *getObject();
	if (m_conditionForEntry != -1 && !me.testModelCondition(m_conditionForEntry)) // RW 0x46E918
	{
		return UPDATE_SLEEP_NONE;
	}
	if (!isIdle())
	{
		return UPDATE_SLEEP_NONE;
	}
	static const unsigned unselectable = (unsigned)CombatNames::status("UNSELECTABLE"); // 3
	if (!m_selectable && !me.testStatus(unselectable))
	{
		me.setStatus(unselectable, true); // RW 0x62684D(3, 1)
	}
	if (m_wildBeast)
	{
		if (Object *prey = closestPrey())
		{
			aiAttackObject(prey, CMD_FROM_AI); // RW 0x66C536(prey, no limit, 2)
			return UPDATE_SLEEP_NONE;
		}
	}
	// two whole-number draws, x then y, from two places of the source
	GameLogicRandom &random = me.logic().random();
	const int distance = (int)m_wanderDistance;
	Coord3D goal = *me.getPosition();
	goal.x = SimMath::sseAdd(SimMath::sseFromInt32(random.getValue(-distance, distance, "WanderAIUpdate.cpp", m_wildBeast ? 0x6D : 0x79)), goal.x);
	goal.y = SimMath::sseAdd(SimMath::sseFromInt32(random.getValue(-distance, distance, "WanderAIUpdate.cpp", m_wildBeast ? 0x6E : 0x7A)), goal.y);
	aiMoveToPosition(goal, CMD_FROM_AI); // RW 0x66C4CA
	return UPDATE_SLEEP_NONE;
}

// Both versions start with the AI's block. Version 1 is what OpenBFME wrote while AmbientAIUpdate ran the civilians: its AI state (xferAIStateBody, loaded after
// the objects) ends with that class's own block
void WanderAIUpdate::xfer(Xfer &x)
{
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	AIUpdateInterface::xfer(x);
	if (x.isLoading())
	{
		m_loadedAmbientState = v.current < 2;
	}
}

void WanderAIUpdate::xferAIStateBody(Xfer &x)
{
	AIUpdateInterface::xferAIStateBody(x);
	if (!m_loadedAmbientState || !x.isLoading())
	{
		return; // retail's class has no state of its own either
	}
	m_loadedAmbientState = false;
	// AmbientAIUpdate::xferAIStateBody: the place the unit was first seen at, and the animals' flight; a civilian used neither
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	bool dropped = false;
	Coord3D origin{ 0.0f, 0.0f, 0.0f };
	x.xferBool(&dropped);
	AIXfer::coord(x, origin);
	if (v.current >= 2)
	{
		ObjectID fleeFrom = INVALID_ID;
		float fleeExtra = 0.0f;
		x.xferObjectID(&fleeFrom);
		x.xferReal(&fleeExtra);
		x.xferBool(&dropped);
	}
}

void WanderAIUpdate::registerClass(ModuleFactory &modules)
{
	modules.bindModuleProc("WanderAIUpdate", MODULETYPE_BEHAVIOR, [](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &info) -> std::unique_ptr<Module> {
		if (!thing->asObject() || !thing->asObject()->logic().aiWorld()) // as AIUpdateInterface::registerClasses
		{
			return makeUnportedModule(thing, data, info.name, info.type, info.interfaceMask);
		}
		return std::make_unique<WanderAIUpdate>(thing, data);
	});
}
