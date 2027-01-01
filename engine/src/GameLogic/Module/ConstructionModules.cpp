// OpenBFME. GPL-3.0.
// See GameLogic/Module/ConstructionModules.h for the sources of every rule.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/Combat/ObjectWeapons.h"
#include "GameLogic/SnapshotXfer.h"
#include "GameLogic/Module/ConstructionModules.h"
#include "GameLogic/ConstructionSite.h"

#include "Common/Audio/AudioRequests.h"

#include "Common/NumericState.h"
#include "Common/BuildAssistant.h"
#include "Common/Player.h"
#include "Common/PlayerTemplate.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/AI/AIEmotionStates.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Combat/WeaponDelivery.h"
#include "GameLogic/Damage.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/Module/ActiveBody.h"
#include "Common/StateHash.h"
#include "Common/Team.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/BuildPlacement.h"
#include "GameLogic/Construction.h"
#include "GameLogic/Module/SMCHelper.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/CastleModules.h"
#include "GameLogic/Module/DozerAIUpdate.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/ObjectFilter.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/SimMath.h"

#include <cstddef>
#include <stdexcept>

namespace
{
void parseOptionalObjectFilter(INI *ini, void *instance, void *store, const void *)
{
	ObjectFilter f;
	ParseObjectFilter(ini, instance, &f, nullptr);
	*static_cast<std::shared_ptr<const ObjectFilter> *>(store) = std::make_shared<const ObjectFilter>(std::move(f));
}

#define FD_OFF(member) (int)offsetof(FoundationAIUpdateModuleData, member)
const FieldParse kFoundationFieldParse[] = {
	{ "RepairHealthPercentPerSecond", INI::parsePercentToReal, nullptr, FD_OFF(m_repairHealthPercentPerSecond) },
	{ "BuildVariation", INI::parseInt, nullptr, FD_OFF(m_buildVariation) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef FD_OFF

#define GB_OFF(member) (int)offsetof(GettingBuiltBehaviorModuleData, member)
const FieldParse kGettingBuiltFieldParse[] = {
	{ "WorkerName", INI::parseAsciiString, nullptr, GB_OFF(m_workerName) },
	{ "EvilWorkerName", INI::parseAsciiString, nullptr, GB_OFF(m_evilWorkerName) },
	{ "TestFaction", INI::parseBool, nullptr, GB_OFF(m_testFaction) },
	{ "SpawnTimer", INI::parseReal, nullptr, GB_OFF(m_spawnTimer) },
	{ "RebuildWhenDead", INI::parseBool, nullptr, GB_OFF(m_rebuildWhenDead) },
	{ "HealWeapon", INI::parseAsciiString, nullptr, GB_OFF(m_healWeapon) },
	{ "RebuildTimeSeconds", INI::parseReal, nullptr, GB_OFF(m_rebuildTimeSeconds) },
	{ "SelfBuildingLoop", INI::parseAsciiString, nullptr, GB_OFF(m_selfBuildingLoop) },
	{ "SelfRepairFromDamageLoop", INI::parseAsciiString, nullptr, GB_OFF(m_selfRepairFromDamageLoop) },
	{ "SelfRepairFromRubbleLoop", INI::parseAsciiString, nullptr, GB_OFF(m_selfRepairFromRubbleLoop) },
	{ "PercentOfBuildCostToRebuildPristine", INI::parsePercentToReal, nullptr, GB_OFF(m_percentOfBuildCostToRebuildPristine) },
	{ "PercentOfBuildCostToRebuildDamaged", INI::parsePercentToReal, nullptr, GB_OFF(m_percentOfBuildCostToRebuildDamaged) },
	{ "PercentOfBuildCostToRebuildReallyDamaged", INI::parsePercentToReal, nullptr, GB_OFF(m_percentOfBuildCostToRebuildReallyDamaged) },
	{ "PercentOfBuildCostToRebuildRubble", INI::parsePercentToReal, nullptr, GB_OFF(m_percentOfBuildCostToRebuildRubble) },
	{ "DisallowRebuildFilter", parseOptionalObjectFilter, nullptr, GB_OFF(m_disallowRebuildFilter) },
	{ "DisallowRebuildRange", INI::parseReal, nullptr, GB_OFF(m_disallowRebuildRange) },
	{ "UseSpawnTimerWithoutWorker", INI::parseBool, nullptr, GB_OFF(m_useSpawnTimerWithoutWorker) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef GB_OFF

#define BB_OFF(member) (int)offsetof(BuildingBehaviorModuleData, member)
const FieldParse kBuildingFieldParse[] = {
	{ "NightWindowName", INI::parseAsciiStringVectorAppend, nullptr, BB_OFF(m_nightWindowName) },
	{ "FireWindowName", INI::parseAsciiStringVectorAppend, nullptr, BB_OFF(m_fireWindowName) },
	{ "GlowWindowName", INI::parseAsciiStringVectorAppend, nullptr, BB_OFF(m_glowWindowName) },
	{ "FireName", INI::parseAsciiStringVectorAppend, nullptr, BB_OFF(m_fireName) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef BB_OFF

template <class Runtime, class Data>
void bindRuntime(ModuleFactory &modules, const char *name)
{
	modules.bindTypedData<Data>(name, MODULETYPE_BEHAVIOR);
	modules.bindModuleProc(name, MODULETYPE_BEHAVIOR, [name](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const Data *typed = dynamic_cast<const Data *>(data);
		if (!typed)
		{
			throw std::logic_error(std::string(name) + ": the module data is not typed");
		}
		return std::make_unique<Runtime>(thing, typed);
	});
}
} // namespace

void FoundationAIUpdateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kFoundationFieldParse);
}
void GettingBuiltBehaviorModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kGettingBuiltFieldParse);
}
void BuildingBehaviorModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kBuildingFieldParse);
}

// ---- FoundationAIUpdate -------------------------------------------------------------------------------------------------------------
FoundationAIUpdate::FoundationAIUpdate(Thing *thing, const FoundationAIUpdateModuleData *data)
	: UpdateModule(thing, data)
	, m_foundationData(data)
{
	// RW 0x85826C (ctor RW 0x858217 / BFME2 0x8551B3): setWakeFrame(object, 1). update never sleeps (it returns 1), so the module keeps its place in the
	// logic's update list and with it in the order of the random draws
	friend_setNextCallFrame(getObject()->logic().getFrame() + 1u);
}

// RW 0x8584DB / BFME2 0x855477
UpdateSleepTime FoundationAIUpdate::update()
{
	Object *plot = getObject();
	CastleMemberBehavior *member = dynamic_cast<CastleMemberBehavior *>(plot->findModule("CastleMemberBehavior"));
	GameLogic &logic = plot->logic();
	if (m_firstUpdate) // RW 0x8584EB: + 0x2C
	{
		adoptStructureOnSite(); // RW 0x8584FB: slot 0x40
		m_firstUpdate = false;
		if (member && member->keepId() == INVALID_ID && member->castleId() != INVALID_ID) // RW 0x858543 / 0x858549
		{
			if (Object *castle = logic.findObjectByID(member->castleId()))
			{
				if (const CastleBehavior *behavior = dynamic_cast<const CastleBehavior *>(castle->findModule("CastleBehavior")))
				{
					member->setKeepId(behavior->keepId()); // RW 0x858573: the castle's + 0x38
				}
			}
		}
	}
	if (plot->isEffectivelyDead() && plot->isKindOfName("WALL_UPGRADE")) // RW 0x85857C / 0x858588 (the rest of the branch is the drawable's)
	{
		return UPDATE_SLEEP_NONE;
	}
	if (!member || member->occupantId() == INVALID_ID || logic.findObjectByID(member->occupantId())) // RW 0x8585EC .. 0x858601
	{
		return UPDATE_SLEEP_NONE;
	}
	Construction::setFoundationOccupant(*plot, INVALID_ID); // RW 0x85860C
	if (plot->isKindOfName("BASE_FOUNDATION") || plot->isKindOfName("BASE_DEFENSE_FOUNDATION") || plot->isKindOfName("EXPANSION_PAD"))
	{
		// OpenBFME occupied-plot presentation: Construction::constructOnPlot hid the pad; it is drawn again now that its occupant is gone
		plot->setDrawableHidden(false);
		const int unselectable = ObjectTemplateInfoBuilder::objectStatusIndex("UNSELECTABLE");
		if (unselectable >= 0) plot->setStatus((unsigned)unselectable, false);
		Construction::setModelConditions(*plot, { "CONSTRUCTION_COMPLETE" }, {});
	}
	return UPDATE_SLEEP_NONE;
}

// RW 0x8583E3 / BFME2 0x85537F: a structure the map (or a base file) placed on the plot becomes its occupant and the plot its producer
void FoundationAIUpdate::adoptStructureOnSite()
{
	Object *plot = getObject();
	const CastleMemberBehavior *member = dynamic_cast<const CastleMemberBehavior *>(plot->findModule("CastleMemberBehavior"));
	if (!member || member->occupantId() != INVALID_ID) // RW 0x8583F3 (the occupant's home is the port's CastleMemberBehavior, S-952)
	{
		return;
	}
	const ThingTemplate &what = *static_cast<const ThingTemplate *>(plot->getTemplate())->getFinalOverride(); // RW 0x85840E: the template's geometry, not the object's own
	ConstructionSite::GeometryFilter overlaps(*plot->getPosition(), ObjectGeometry::shapesOf(what), plot->getOrientation(), true); // RW 0x858425
	PartitionFilterFn needsFoundation([](Object &o) { return o.isKindOfName("NEED_BASE_FOUNDATION"); });                     // RW 0x858436: KindOf 0x69
	const float radius = SimMath::mulf32(ConstructionSite::templateBoundingSphereRadius(what), 1.1f); // RW 0x85846B: * RW 0xBE4398
	Object *structure = plot->logic().partition().getClosestObject(*plot->getPosition(), radius, FROM_BOUNDINGSPHERE_2D, { &needsFoundation, &overlaps });
	// RW 0x8584AF: a defence plot takes base defences only, any other plot anything else
	if (!structure || plot->isKindOfName("BASE_DEFENSE_FOUNDATION") != structure->isKindOfName("FS_BASE_DEFENSE"))
	{
		return;
	}
	Construction::setFoundationOccupant(*plot, structure->getID()); // RW 0x8584BF
	structure->setProducer(plot);                                   // RW 0x8584C7
}

void FoundationAIUpdate::onCapture(Player *oldOwner, Player *newOwner)
{
	(void)oldOwner;
	Team *to = newOwner ? newOwner->getDefaultTeam() : nullptr;
	const CastleMemberBehavior *member = dynamic_cast<const CastleMemberBehavior *>(getObject()->findModule("CastleMemberBehavior"));
	if (!to || !member || member->occupantId() == INVALID_ID)
	{
		return;
	}
	if (Object *occupant = getObject()->logic().findObjectByID(member->occupantId()))
	{
		occupant->setTeam(to);
	}
}

Object *FoundationAIUpdate::construct(const ThingTemplate &what, const Coord3D &pos, float angle, Player &owner, bool instant)
{
	return Construction::constructOnPlot(*getObject(), what, pos, angle, owner, instant);
}

Object *FoundationAIUpdate::createOnSite(const ThingTemplate &what, const Coord3D &pos, float angle, Player &owner, bool instant)
{
	// RW 0x859198 (template, position and owner are references here: the null tests of RW 0x85919B .. 0x8591B0 hold)
	GameLogic &logic = getObject()->logic();
	ConstructionSite::clearSiteForFoundation(logic, what, pos, angle); // RW 0x8591C3
	Object *made = construct(what, pos, angle, owner, instant);          // RW 0x8591DF: slot 7 (0x1C)
	ConstructionSite::moveObjectsForFoundation(logic, *getObject(), what, pos, angle, owner); // RW 0x8591F4, whatever construct answered
	return made;
}

// ---- GettingBuiltBehavior (lane BUILD-2: RotWK's runtime) --------------------------------------------------------------------------
namespace
{
// RW Object + 0x10C model condition bits by the binary's name (Construction::modelConditionIndex)
void setCondition(Object &obj, const char *name, bool on)
{
	obj.setModelConditionState(Construction::modelConditionIndex(name), on);
}

// RW 0x5E417A / 0x5E3B79 (clear a mask), 0x68D607 (clearAndSet)
void clearConditions(Object &obj, const std::vector<const char *> &names)
{
	Construction::setModelConditions(obj, names, {});
}

ActiveBody *activeBody(Object &obj)
{
	return dynamic_cast<ActiveBody *>(obj.getBodyModule());
}

// RW body vslot 0x14 (RW 0x8C1D75): health / max health left in the FPU (PC24), 0 when max health <= 0; the callers multiply by 100.0 in the FPU and store (RW 0x85807B)
float percentOfHealth(const BodyModuleInterface &body)
{
	const float maxHealth = body.getMaxHealth();
	const double fraction = maxHealth > 0.0f ? SimMath::pc24DivW((double)body.getHealth(), (double)maxHealth) : 0.0;
	return SimMath::fstpDword(SimMath::pc24MulW(fraction, 100.0));
}
} // namespace

GettingBuiltBehavior::GettingBuiltBehavior(Thing *thing, const GettingBuiltBehaviorModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
	// RW 0x857399 ends with 0x850C32(object, 1): the module runs from the next frame on (every structure with the module, built or not)
	setWakeFrame(getObject(), UPDATE_SLEEP_NONE);
}

// RW 0x68C933(&damager, 4): HordeContain's provider first, otherwise the body's last-damage record.
bool GettingBuiltBehavior::recentlyDamaged() const
{
	ObjectID attacker = INVALID_ID;
	return emotionAttackedWithin(*getObject(), 4u, attacker);
}

// RW 0x8561C0 / 0x79A09D. +0x14 is the keep, not the plot occupant.
bool GettingBuiltBehavior::castleBlocks() const
{
	const CastleMemberBehavior *member = dynamic_cast<const CastleMemberBehavior *>(getObject()->findModule("CastleMemberBehavior"));
	if (!member || member->keepId() == INVALID_ID || member->keepId() == getObject()->getID())
	{
		// RW 0x79ACED: the keep sets +0x24 and records its own ID at +0x14.
		return false;
	}
	// RW 0x79A09D: no keep, a dead one (+ 0x458 bit 0), or one with BASE_BUILD / JUST_BUILT / ACTIVELY_BEING_CONSTRUCTED / DYING (Object + 0x124 bits 27 / 26,
	// + 0x114 bit 5, + 0x110 bit 30 of the model condition flags at Object + 0x10C: bits 219 / 218 / 69 / 62)
	static const int kBaseBuild = CombatNames::modelCondition("BASE_BUILD");
	static const int kJustBuilt = CombatNames::modelCondition("JUST_BUILT");
	static const int kBeingBuilt = CombatNames::modelCondition("ACTIVELY_BEING_CONSTRUCTED");
	static const int kDying = CombatNames::modelCondition("DYING");
	const Object *keep = getObject()->logic().findObjectByID(member->keepId());
	return !keep || keep->isEffectivelyDead() || keep->testModelCondition(kBaseBuild) || keep->testModelCondition(kJustBuilt) ||
		keep->testModelCondition(kBeingBuilt) || keep->testModelCondition(kDying);
}

bool GettingBuiltBehavior::canRebuild() const
{
	if (isConstructing())
	{
		return false;
	}
	const BodyModuleInterface *body = getObject()->getBodyModule();
	if (!body)
	{
		throw std::runtime_error("GettingBuiltBehavior::canRebuild: missing body (RW 0x856501)");
	}
	if (m_data->m_spawnTimer >= 0.0f)
	{
		if (body->getDamageState() != BODY_RUBBLE) { return false; }
	}
	else
	{
		const GameLogic &logic = getObject()->logic();
		const GameLogicSettings &settings = logic.settings();
		if (!settings.repairDamageDelayLoaded && !selfRepairVerified(logic))
		{
			throw std::runtime_error("GettingBuiltBehavior::canRebuild: TimeAfterDamageUntilRepairAllowed was not loaded");
		}
		ObjectID attacker = INVALID_ID;
		if (emotionAttackedWithin(*getObject(), settings.timeAfterDamageUntilRepairAllowed, attacker))
		{
			return false;
		}
		if (SimMath::divf32(body->getHealth(), body->getMaxHealth()) >= 1.0f) { return false; } // body vslot 0x14, the health fraction
	}
	return !castleBlocks();
}

bool GettingBuiltBehavior::selfRepairVerified(const GameLogic &logic)
{
	return logic.edition() == GameEdition::RotWK201;
}

float GettingBuiltBehavior::neighborhoodRebuildCost(const Player &player) const
{
	const Object &source = *getObject();
	if (!source.isEffectivelyDead()) { return 0.0f; }
	float result = canRebuild() ? rebuildCost(player) : 0.0f;
	for (int direction : { 1, -1 })
	{
		ObjectID id = source.getID();
		for (;;)
		{
			id += direction;
			const Object *object = source.logic().findObjectByID(id);
			if (!object || !ObjectFilterMatch::isEquivalentTo(object->getTemplate(), source.getTemplate()) || !object->isEffectivelyDead()) { break; }
			const auto *building = dynamic_cast<const GettingBuiltBehavior *>(object->findModule("GettingBuiltBehavior"));
			if (building && building->canRebuild())
			{
				result = SimMath::fstpDword(SimMath::pc24AddW(result, building->rebuildCost(player)));
			}
		}
	}
	return result;
}

void GettingBuiltBehavior::killBuilder(Object &builder)
{
	// RW 0x857270: the builder's model condition bit 252 (Object + 0x128 bit 28) is set first, then RW 0x698EC3: UNRESISTABLE, DEATH_FADED, amount = its max health, kill
	builder.setModelConditionState(252, true);
	DamageInfo info;
	info.m_input.m_sourceID = 0;
	info.m_input.m_damageType = DAMAGE_UNRESISTABLE;
	info.m_input.m_deathType = DEATH_FADED;
	info.m_input.m_amount = builder.getBodyModule() ? builder.getBodyModule()->getMaxHealth() : 0.0f;
	info.m_input.m_kill = true;
	builder.attemptDamage(info);
}

// RW 0x85730B (the first call of the destructor RW 0x85750D): the structure's builder (+ 0x7C, found with RW 0x449681) is killed with RW 0x698EC3(8 = UNRESISTABLE,
// 0x16 = FADED) when the structure spawned it (+ 0x3C, set by the spawn RW 0x857A19). Unlike RW 0x857270 no model condition bit is set first. Without it a
// NoSelect worker (GondorWorkerNoSelect, ...: DOZER, UNATTACKABLE) outlived its deleted structure, idle for good, and kept its player alive (S-420)
void GettingBuiltBehavior::killSpawnedWorkerOnDelete()
{
	Object *obj = getObject();
	AudioApi::stopHeldSound(AudioApi::HELD_BUILDING_LOOP, obj->getID()); // RW 0x857545 (lane AUDIO-3): the destructor RW 0x85750D removes the building loop (right after RW 0x85730B; the order touches no logic state)
	Object *builder = obj->logic().findObjectByID(obj->getBuilderID());
	if (!builder || !m_workerSpawned)
	{
		return;
	}
	DamageInfo info;
	info.m_input.m_sourceID = 0;
	info.m_input.m_damageType = DAMAGE_UNRESISTABLE;
	info.m_input.m_deathType = DEATH_FADED;
	info.m_input.m_amount = builder->getBodyModule() ? builder->getBodyModule()->getMaxHealth() : 0.0f;
	info.m_input.m_kill = true;
	builder->attemptDamage(info);
}

// lane PLAY-4: RW 0x856434 (module vtable RW 0xC56D24 slot 5, onObjectCreated; the object's status mask is applied by then). The worker template is the data's
// EvilWorkerName (+0x18) when TestFaction (+0x1C) is set and the owner's player template is evil (+0x1BC), else WorkerName (+0x14), looked up by name
// (RW 0x6D1305; no owner: none). A WALL_SEGMENT structure, or a WALL_HUB whose worker is missing or is itself a WALL_SEGMENT or WALL_HUB (template KindOf bits
// + 0x11C & 0x20000000 / + 0x118 & 0x10000000), starts building itself (interface slot 4 with force 1). Then a structure created PENDING_CONSTRUCTION (status
// 0x57: the dozer's phantom, RW 0x88D29D) disables its production (RW 0x68C327(0) -> slot 0x60 with 1): canQueueCreateUnit answers FACTORY_IS_DISABLED
// until finishConstruction enables it again (RW 0x8569B5)
void GettingBuiltBehavior::onObjectCreated()
{
	Object *obj = getObject();
	GameLogic &logic = obj->logic();
	const ThingTemplate *worker = nullptr;
	if (Player *owner = obj->getControllingPlayer())
	{
		const bool evil = m_data->m_testFaction && owner->getPlayerTemplate() && owner->getPlayerTemplate()->m_evil;
		worker = logic.things().findTemplate(evil ? m_data->m_evilWorkerName : m_data->m_workerName);
	}
	static const int wallSegment = ObjectTemplateInfoBuilder::kindOfIndex("WALL_SEGMENT");
	static const int wallHub = ObjectTemplateInfoBuilder::kindOfIndex("WALL_HUB");
	auto kindOf = [&](const ThingTemplate &t, int bit) { return bit >= 0 && MaskTest(logic.templateInfo(&t).kindOf, (unsigned)bit); };
	const ThingTemplate &self = *obj->getTemplate();
	if (kindOf(self, wallSegment) || (kindOf(self, wallHub) && (!worker || kindOf(*worker, wallSegment) || kindOf(*worker, wallHub))))
	{
		startConstruction(true);
	}
	static const int pending = ObjectTemplateInfoBuilder::objectStatusIndex("PENDING_CONSTRUCTION");
	if (pending >= 0 && obj->testStatus((unsigned)pending))
	{
		if (ProductionUpdateInterface *pu = obj->getProductionUpdate())
		{
			pu->setFactoryDisabled(true);
		}
	}
}

// RW 0x857238: true while a builder holds the structure. A builder that is not this structure's ally is killed; after completion (+0x30) an idle builder is released (a
// spawned worker fades away)
bool GettingBuiltBehavior::checkBuilder()
{
	Object *obj = getObject();
	GameLogic &logic = obj->logic();
	if (!m_releaseBuilder && !castleBlocks())
	{
		Object *builder = logic.findObjectByID(obj->getBuilderID());
		if (!builder || builder->getRelationship(*obj) == ALLIES)
		{
			return false;
		}
		killBuilder(*builder);
		return true;
	}
	Object *builder = logic.findObjectByID(obj->getBuilderID());
	if (builder && obj->getBuilderID() != obj->getID())
	{
		AIUpdateInterface *ai = builder->getAIUpdateInterface();
		if (!ai || !ai->isIdle())
		{
			return true;
		}
		if (m_workerSpawned)
		{
			killBuilder(*builder);
		}
		obj->setBuilder(nullptr);
	}
	m_releaseBuilder = false;
	return true;
}

float GettingBuiltBehavior::rebuildCost(const Player &player) const
{
	// RW 0x85657E: (float)calcCostToBuild(template, owner, no producer, -1) * the percent of the body's damage state (data + 0x30 + state * 4), x87
	const Object *obj = getObject();
	const int cost = BuildAssistant::calcCostToBuild(*obj->getTemplate(), &player, nullptr, -1);
	const float percents[4] = { m_data->m_percentOfBuildCostToRebuildPristine, m_data->m_percentOfBuildCostToRebuildDamaged, m_data->m_percentOfBuildCostToRebuildReallyDamaged,
		m_data->m_percentOfBuildCostToRebuildRubble };
	const int state = obj->getBodyModule() ? (int)obj->getBodyModule()->getDamageState() : 0;
	return SimMath::fstpDword(SimMath::pc24MulW((double)cost, (double)percents[state < 0 || state > 3 ? 0 : state]));
}

namespace
{
// RW 0x8561F9 / 0x85623D: (int)ceil of the x87 price
int rebuildPrice(float cost)
{
	return (int)SimMath::ftol2Low32(SimMath::ceilD((double)cost));
}
} // namespace

bool GettingBuiltBehavior::canAffordRebuild(const Player &player) const
{
	// RW 0x8561EA: the money (player + 0x94) >= (unsigned)ceil(rebuildCost)
	const int price = rebuildPrice(rebuildCost(player));
	return (std::uint32_t)price <= player.getMoney()->countMoney();
}

void GettingBuiltBehavior::payRebuildCost(Player &player)
{
	// RW 0x856227: + 0x38 = ceil(rebuildCost); the money is withdrawn through the score keeper (RW 0x7B17EF)
	const int price = rebuildPrice(rebuildCost(player));
	m_pricePaid = price;
	player.withdrawMoney((std::uint32_t)price, true);
}

void GettingBuiltBehavior::startConstruction(bool force)
{
	Object *obj = getObject();
	GameLogic &logic = obj->logic();
	Player *player = obj->getControllingPlayer();
	if (!player)
	{
		return;
	}
	if (!force && !canAffordRebuild(*player))
	{
		return;
	}
	ActiveBody *body = activeBody(*obj);
	if (!body)
	{
		logic.reportError("GettingBuiltBehavior: '" + obj->getTemplate()->getName() + "' has no ActiveBody to build on [S-650]");
		return;
	}
	const float healthBefore = body->getHealth(); // RW 0x8566FB (body slot 0x10)
	m_constructing = true;
	if (!force)
	{
		payRebuildCost(*player);
	}
	if (m_buildFrames == 0)
	{
		// RW 0x856736: calcTimeToBuild(owner, no producer, -1)
		const int frames = BuildAssistant::calcTimeToBuild(*obj->getTemplate(), player, nullptr, -1, logic.productionSettings(), logic);
		m_buildFrames = (UnsignedInt)frames;
	}
	m_rebuilding = obj->isEffectivelyDead();
	if (m_rebuilding)
	{
		// RW 0x856762 ff: Player + 0x3DC's RW 0x79F0E1(object, 1) and Object + 0x456 = 0 are not identified (stop S-653); lane BACKLOG2: then
		// moveObjectsForConstruction(the template, the position, the orientation, the player) (RW 0x85679D -> RW 0x797465) moves the units off the site
		logic.noteStop("[S-653] GettingBuiltBehavior: a dead structure starts its rebuild (RW 0x8566DF): Player + 0x3DC's RW 0x79F0E1 and Object + 0x456 are not ported");
		ConstructionSite::moveObjectsForConstruction(logic, *static_cast<const ThingTemplate *>(obj->getTemplate()), *obj->getPosition(), obj->getOrientation(), *player);
	}
	if (!m_forceComplete)
	{
		if (m_rebuilding)
		{
			obj->setConstructionPercent(0.0f);
		}
		obj->setStatus(87, false); // PENDING_CONSTRUCTION
		if (m_completedOnce)
		{
			obj->setStatus(20, true); // UNDERGOING_REPAIR
		}
		obj->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, true);
	}
	else
	{
		obj->setConstructionPercent(-1.0f);
	}
	if (!m_rebuilding && !m_forceComplete)
	{
		obj->setConstructionPercent(percentOfHealth(*body));
	}
	else
	{
		obj->friend_setEffectivelyDead(false); // RW 0x68D950(0)
		m_completedOnce = false;
	}
	if (m_rebuilding || (!m_completedOnce && !m_forceComplete))
	{
		Construction::setModelConditions(*obj, { "AWAITING_CONSTRUCTION" }, { "PARTIALLY_CONSTRUCTED", "ACTIVELY_BEING_CONSTRUCTED" });
	}
	m_healWeaponFired = false;
	setCondition(*obj, "RUBBLE", false);
	setCondition(*obj, "DYING", false);
	setCondition(*obj, "POST_COLLAPSE", false);
	obj->setBuilder(obj);
	m_workerSpawned = false;
	setWakeFrame(obj, UPDATE_SLEEP_NONE); // RW 0x850C32(object, 1)
	// RW 0x8568B3 .. 0x85694A (lane AUDIO-3): the loop kept at module + 0x24 is removed, then the data's SelfRepairFromRubbleLoop (data + 0x10) when rebuilding
	// (+0x35), else SelfRepairFromDamageLoop (+0xC) when completed once (+0x33), else SelfBuildingLoop (+0x8) is added for the object (RW 0x6DB5B3 with its id)
	// and its handle kept (field table RW 0xC56B38: the three rows, parser RW 0x73B217). Fire-and-forget: the handle lives on the audio side
	AudioApi::postHeldSound(AudioApi::HELD_BUILDING_LOOP, m_rebuilding ? m_data->m_selfRepairFromRubbleLoop : m_completedOnce ? m_data->m_selfRepairFromDamageLoop : m_data->m_selfBuildingLoop,
		obj->getID(), obj->getID());
	obj->updateUpgradeModules();         // RW 0x6936FE
	body->friend_setHealthRaw(healthBefore); // RW body slot 0xAC (RW 0x5015C6): the health stored back
	obj->friend_setEffectivelyDead(false);   // RW 0x68D950(0)
	m_checkCompletion = true;
}

void GettingBuiltBehavior::stopConstruction()
{
	Object *obj = getObject();
	if (!m_constructing)
	{
		return;
	}
	m_constructing = false;
	setCondition(*obj, "PARTIALLY_CONSTRUCTED", false);
	setCondition(*obj, "ACTIVELY_BEING_CONSTRUCTED", false);
	obj->setStatus(20, false); // UNDERGOING_REPAIR
	obj->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, false);
	AudioApi::stopHeldSound(AudioApi::HELD_BUILDING_LOOP, obj->getID()); // RW 0x85669B (lane AUDIO-3): the building loop is removed
}

void GettingBuiltBehavior::finishConstruction(Object *other)
{
	Object *obj = getObject();
	// RW 0x8569B1 ff: the production update is enabled again first (RW 0x68C327(0) -> slot 0x60 with 0, lane PLAY-4: setFactoryDisabled, the counterpart of
	// onObjectCreated's), then the module of RW 0x68C3A3 is told (slot 0x28): not identified (stop S-653)
	if (ProductionUpdateInterface *pu = obj->getProductionUpdate())
	{
		pu->setFactoryDisabled(false);
	}
	if (!m_constructing)
	{
		// RW 0x8569E9: a score / radar event (0x7379CB, 0xD) is the client's; without a WorkerName a builder `other` that this structure produced and that builds it fades away
		if (m_data->m_workerName.empty() && other && obj->getBuilderID() == other->getID() && other->getProducerID() == obj->getID() && other->getID() != obj->getID())
		{
			killBuilder(*other);
		}
		if (!m_data->m_workerName.empty())
		{
			return; // RW 0x856A14 .. 0x856A2C (lane AUDIO-3 r2): with a WorkerName the function leaves here; the loop removal and m_rebuilding = false (RW 0x856B30) are skipped
		}
		AudioApi::stopHeldSound(AudioApi::HELD_BUILDING_LOOP, obj->getID()); // RW 0x856A65 -> 0x856B11 (lane AUDIO-3)
	}
	else
	{
		m_constructing = false;
		obj->setConstructionPercent(-1.0f);
		obj->setStatus(20, false); // UNDERGOING_REPAIR
		obj->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, false);
		setCondition(*obj, "AWAITING_CONSTRUCTION", false);
		clearConditions(*obj, { "PARTIALLY_CONSTRUCTED", "ACTIVELY_BEING_CONSTRUCTED" });
		// INFERENCE (S-650): RW 0x856AEE calls onBuildComplete (RW 0x6902F5 -> 0x68D252); the call that counts the command points of a self-built structure
		// (RW 0x68E0C2, reached through RW 0x6AA72B in the dozer path, which calls this function first: lane PLAY-4) was not located here; the count is made
		// here as before
		obj->addToPlayerCommandPoints();
		obj->friend_onBuildComplete();
		// slot 2 RW 0x8574AE: the next self-build / repair lasts ftol(max(1.0, 5 * RebuildTimeSeconds)) frames (SSE product)
		const float frames = SimMath::mulf32(SimMath::sseFromInt32(5), m_data->m_rebuildTimeSeconds);
		m_buildFrames = (UnsignedInt)SimMath::ftol2Low32((double)(1.0f > frames ? 1.0f : frames));
		if (obj->getBuilderID() == obj->getID())
		{
			obj->setBuilder(nullptr);
			m_workerSpawned = false;
		}
		AudioApi::stopHeldSound(AudioApi::HELD_BUILDING_LOOP, obj->getID()); // RW 0x856B11 (lane AUDIO-3): the building loop is removed
	}
	m_rebuilding = false; // RW 0x856B30
}

void GettingBuiltBehavior::spawnWorkerOrStart(bool force)
{
	Object *obj = getObject();
	GameLogic &logic = obj->logic();
	if (m_data->m_workerName.empty())
	{
		startConstruction(force);
		return;
	}
	Player *player = obj->getControllingPlayer();
	if (!player || !player->getPlayerTemplate() || !player->getPlayerTemplate()->m_playableSide)
	{
		return; // RW 0x857A65: the owner's template must be a PlayableSide (RW 0x6AAC66: template + 0x151)
	}
	const std::string &name = m_data->m_testFaction && player->getPlayerTemplate()->m_evil ? m_data->m_evilWorkerName : m_data->m_workerName;
	const ThingTemplate *tt = logic.things().findTemplate(name);
	if (!tt)
	{
		logic.reportError("GettingBuiltBehavior: the worker '" + name + "' of '" + obj->getTemplate()->getName() + "' is not a template (retail spawns nothing)");
		return;
	}
	if (!player->getDefaultTeam())
	{
		return;
	}
	Object *worker = logic.newObject(tt, player->getDefaultTeam(), ObjectStatusMaskType{});
	if (!worker)
	{
		return;
	}
	Coord3D pos = *obj->getPosition();
	worker->setPosition(&pos); // RW 0x857AE2
	worker->setProducer(obj);
	obj->setBuilder(worker);
	m_workerSpawned = true;
	if (obj->isEffectivelyDead())
	{
		// RW 0x857B0B ff: the dead structure comes back as a foundation
		obj->friend_setEffectivelyDead(false);
		obj->setConstructionPercent(0.0f);
		obj->setStatus(87, false);
		obj->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, true);
		setCondition(*obj, "RUBBLE", false);
		setCondition(*obj, "DYING", false);
		setCondition(*obj, "POST_COLLAPSE", false);
		setCondition(*obj, "ACTIVELY_BEING_CONSTRUCTED", true);
	}
	if (DozerAIUpdate *dozer = dynamic_cast<DozerAIUpdate *>(worker->getAIUpdateInterface()))
	{
		// RW 0x857B9B: under construction -> resume construction (RW 0x771526), else repair (RW 0x7714C1), CMD_FROM_AI
		if (obj->isUnderConstruction())
		{
			dozer->resumeConstruction(*obj);
		}
		else
		{
			dozer->repair(*obj);
		}
	}
	else if (worker->getAIUpdateInterface())
	{
		logic.reportError("GettingBuiltBehavior: the worker '" + name + "' has no dozer AI in this port [S-650]");
	}
	m_checkCompletion = true;
}

const char *GettingBuiltBehavior::castleLeaseStopLine()
{
	return "[S-6015] GettingBuiltBehavior::checkCompletion keeps PARTIALLY_CONSTRUCTED / ACTIVELY_BEING_CONSTRUCTED while the SMCHelper lease of a CastleBehavior "
	       "structure's completion runs (inference: retail clears both unconditionally, RW 0x857CFA .. 0x857D3F)";
}

// RW 0x857BDA
void GettingBuiltBehavior::checkCompletion()
{
	Object *obj = getObject();
	GameLogic &logic = obj->logic();
	BodyModuleInterface *body = obj->getBodyModule();
	if (!body)
	{
		return;
	}
	const bool forced = m_forceComplete; // slot 11
	Object *builder = logic.findObjectByID(obj->getBuilderID());
	if (m_checkCompletion && (forced || !(body->getHealth() < body->getMaxHealth())))
	{
		const float percent = obj->getConstructionPercent();
		if (percent >= 100.0f || percent == -1.0f)
		{
			if (!builder)
			{
				m_workerSpawned = false;
			}
			else if (builder->getAIUpdateInterface() && builder != obj && builder->isKindOfName("DOZER"))
			{
				if (!m_workerSpawned)
				{
					obj->setBuilder(nullptr);
					m_workerSpawned = false;
				}
				else
				{
					builder->getAIUpdateInterface()->aiIdle(CMD_FROM_AI); // RW 0x857C9E (RW 0x66831A before it is a debug log)
					m_releaseBuilder = true;
				}
			}
			if (!forced || !obj->isKindOfName("COMMANDCENTER"))
			{
				setCondition(*obj, "DAMAGED", false);
				setCondition(*obj, "REALLYDAMAGED", false);
			}
			setCondition(*obj, "AWAITING_CONSTRUCTION", false);
			// When DozerAIUpdate completes a CastleBehavior structure (both editions: RW 0x88DEFD..0x88DF51;
			// DONOR BFME2 1.06 0x88AC08..0x88AC5C), SMCHelper holds PARTIALLY_CONSTRUCTED and
			// ACTIVELY_BEING_CONSTRUCTED for 5 frames so DefaultModelConditionState { Model = None }
			// does not appear before unpack. Do not let GettingBuiltBehavior's 5-frame poll wipe those
			// active SMCHelper leases early when Dozer completion already finished construction.
			const SMCHelper *smc = !m_constructing ? dynamic_cast<const SMCHelper *>(obj->findModule("SMCHelper")) : nullptr;
			const int activeBit = Construction::modelConditionIndex("ACTIVELY_BEING_CONSTRUCTED");
			const int partialBit = Construction::modelConditionIndex("PARTIALLY_CONSTRUCTED");
			// INFERENCE (S-6015): retail clears both flags here unconditionally (RW 0x857CFA .. 0x857D3F: Object + 0x114 bits 5 / 4, each followed by
			// RW 0x68B53C); the SMCHelper test is this port's, so the lease set by the completion above outlives this poll.
			const bool keepActive = smc && smc->hasSpecialModelConditionState(activeBit);
			const bool keepPartial = smc && smc->hasSpecialModelConditionState(partialBit);
			if (keepActive || keepPartial)
			{
				logic.noteStop(castleLeaseStopLine());
			}
			if (!keepActive)
			{
				obj->setModelConditionState(activeBit, false);
			}
			if (!keepPartial)
			{
				obj->setModelConditionState(partialBit, false);
			}
			obj->setStatus(20, false);
			obj->setStatus(OBJECT_STATUS_UNDER_CONSTRUCTION, false);
			if (m_constructing)
			{
				finishConstruction(nullptr);
			}
			// RW 0x857D6C .. 0x857DBA: the first completion (module byte +0x33 = m_completedOnce) from logic frame 5 on sends the structure's VoiceFullyCreated
			// (voice event 0x7E2: its EVA id is the "building complete" announcement) to the client voice picker: fire-and-forget audio (lane AUDIO-2)
			if (!m_completedOnce && obj->logic().getFrame() >= 5)
			{
				AudioApi::postUnitVoice(0x7E2, obj->getID());
			}
			m_spawnTimer = m_data->m_spawnTimer;
			m_completedOnce = true;
			m_forceComplete = false;
			m_checkCompletion = false;
			return;
		}
	}
	// RW 0x857DEA .. 0x857E63 / BFME2 0x854D6C .. 0x854DE5: the idle builder of a structure that was never completed (and whose builder is not released) is
	// DEPLOYED (Object + 0x118 bit 4) when its edge is more than 1.5 of its bounding radii from the structure (the squares, x87 PC24), and turns towards the
	// structure at its locomotor's rate
	AIUpdateInterface *builderAI = builder && builder != obj ? builder->getAIUpdateInterface() : nullptr;
	if (m_completedOnce || m_releaseBuilder || !builderAI || !builderAI->isIdle())
	{
		return;
	}
	const double reach = (double)SimMath::mulf32(CombatQueries::boundingCircleRadius(*builder), 1.5f); // RW 0xBDE8C8
	if (CombatQueries::edgeDistanceSquared2D(*obj, *obj->getPosition(), *builder, *builder->getPosition()) > NumericState::pc24MulD(reach, reach)) // RW 0x66352C
	{
		setCondition(*builder, "DEPLOYED", true);
	}
	if (Locomotor *loco = builderAI->curLocomotor()) // retail calls it without a test
	{
		// RW 0x5E6810: the yaw of RW 0x5E60C7, then the locomotor's matrix (+ 0x68) becomes the builder's transform
		LocomotorHost &host = builderAI->locomotorHost();
		loco->rotateTowardsWrapper(host, *obj->getPosition(), nullptr);
		host.setTransform(loco->matrix());
	}
}

// RW 0x857818
void GettingBuiltBehavior::checkRestart()
{
	Object *obj = getObject();
	GameLogic &logic = obj->logic();
	// RW 0x856E1F / 0x856E5C: the wall hub's segment list (+0x40) and its flag (+0x3E) are WallHubBehavior's (S-307)
	BodyModuleInterface *body = obj->getBodyModule();
	if (!body)
	{
		return;
	}
	if (obj->isEffectivelyDead())
	{
		if (!m_data->m_rebuildWhenDead)
		{
			return;
		}
		// RW 0x857873 / BFME2 0x8547F5: the partition's objects within DisallowRebuildRange of the position (distance type 1, RW 0xA3AE50: 2D, from the objects' bounding circles)
		// that the DisallowRebuildFilter allows for this object's owner (wrapper RW 0xBE4CC8, flag 1); one that is alive and not this object blocks the rebuild
		// (the answer does not depend on the order). A template without the row has no filter here: nothing blocks (inference: RW's default filter at data + 0x40
		// was not read, S-654)
		if (m_data->m_disallowRebuildFilter)
		{
			PartitionFilterFn blocks([&](Object &o) {
				return &o != obj && !o.isEffectivelyDead() && ObjectFilterMatch::allows(logic, *m_data->m_disallowRebuildFilter, o, obj->getControllingPlayer());
			});
			if (!logic.partition().iterateObjectsInRange(*obj->getPosition(), m_data->m_disallowRebuildRange, FROM_BOUNDINGSPHERE_2D, { &blocks }, ITER_FASTEST).empty())
			{
				return;
			}
		}
	}
	if (!(body->getHealth() < body->getMaxHealth()))
	{
		return;
	}
	if (castleBlocks())
	{
		return;
	}
	const bool recently = !m_rebuilding && recentlyDamaged();
	Object *builder = logic.findObjectByID(obj->getBuilderID());
	const bool builderIsHub = builder && builder->isKindOfName("WALL_HUB");
	if (m_data->m_workerName.empty() && (!builder || builder == obj || builderIsHub))
	{
		if (recently || m_constructing)
		{
			return;
		}
		if (!m_data->m_useSpawnTimerWithoutWorker)
		{
			if (!(0.0f < m_spawnTimer) && m_spawnTimer != 0.0f)
			{
				return;
			}
		}
		else
		{
			if (0.0f < m_spawnTimer)
			{
				m_spawnTimer = SimMath::subf32(m_spawnTimer, 1.0f);
			}
			if (!(m_spawnTimer < 0.0f) && m_spawnTimer != 0.0f)
			{
				return;
			}
		}
	}
	else
	{
		if (builder && !builder->isEffectivelyDead())
		{
			return;
		}
		if (0.0f < m_spawnTimer && !recently)
		{
			m_spawnTimer = SimMath::subf32(m_spawnTimer, 1.0f);
		}
		if (0.0f < m_spawnTimer)
		{
			return;
		}
	}
	spawnWorkerOrStart(true); // slot 1 (RW 0x857A04)
}

UpdateSleepTime GettingBuiltBehavior::update()
{
	Object *obj = getObject();
	GameLogic &logic = obj->logic();
	const UpdateSleepTime oneSecond = UPDATE_SLEEP(5); // RW 0xD9F608 = LOGICFRAMES_PER_SECOND
	const bool dead = obj->isEffectivelyDead();
	if (m_wasDead != dead && m_data->m_rebuildWhenDead)
	{
		m_wasDead = dead;
		m_spawnTimer = m_data->m_spawnTimer;
		if (dead)
		{
			m_releaseBuilder = true;
		}
	}
	const bool recently = !m_rebuilding && recentlyDamaged();
	const bool builderBusy = checkBuilder();
	const bool constructing = m_constructing;
	bool otherBuilder = false;
	if (obj->getBuilderID() != obj->getID() && !m_workerSpawned)
	{
		const Object *b = logic.findObjectByID(obj->getBuilderID());
		otherBuilder = b && !b->isKindOfName("WALL_HUB");
	}
	if (dead || (m_data->m_spawnTimer >= 0.0f && recently && !m_forceComplete))
	{
		stopConstruction(); // RW 0x8580AC (slot 5)
		checkCompletion();
		checkRestart();
		return oneSecond;
	}
	if (!constructing || otherBuilder || castleBlocks())
	{
		if (builderBusy)
		{
			return UPDATE_SLEEP_NONE;
		}
		checkCompletion();
		checkRestart();
		return oneSecond;
	}
	if (!m_forceComplete && builderBusy)
	{
		return UPDATE_SLEEP_NONE;
	}
	if (!m_healWeaponFired && obj->getConstructionPercent() >= 75.0f)
	{
		m_healWeaponFired = true;
		if (!m_data->m_healWeapon.empty())
		{
			// RW 0x857FAA: TheWeaponStore->createAndFireTempWeapon(HealWeapon, object, object position) (RW 0x6CF530, ObjectWeapons::createAndFireTempWeapon since
			// lane DECOMP-1). No retail template has a HealWeapon. A name the store lacks is an error (PLAN rule 10).
			const WeaponTemplate *wt = TheWeaponStore ? TheWeaponStore->findWeaponTemplate(m_data->m_healWeapon) : nullptr;
			if (!wt)
			{
				logic.reportError("GettingBuiltBehavior: the HealWeapon '" + m_data->m_healWeapon + "' of '" + obj->getTemplate()->getName() + "' is not a weapon");
			}
			else
			{
				const Coord3D at = *obj->getPosition();
				ObjectWeapons::createAndFireTempWeapon(wt, obj, at); // RW 0x857FAA -> RW 0x6CF530 (lane DECOMP-1: the full temporary weapon)
				++m_healWeaponShots;
			}
		}
	}
	if (BodyModuleInterface *body = obj->getBodyModule())
	{
		// RW 0x857FBD: max health / (float)(unsigned)buildFrames, x87 PC24 (one rounding: the float quotient)
		const float amount = SimMath::fstpDword(SimMath::pc24DivW((double)body->getMaxHealth(), SimMath::fildU32(m_buildFrames)));
		if (obj->isKindOfName("WALL_SEGMENT"))
		{
			// RW 0x857FD6: a wall segment re-registers its pathfinder footprint when this heal takes its health across 20 % of the max (PC24 products / sums)
			const float threshold = SimMath::fstpDword(SimMath::pc24MulW((double)body->getMaxHealth(), (double)0.2f));
			const float h = body->getHealth();
			if (threshold <= h && (double)h < SimMath::pc24AddW((double)threshold, (double)amount))
			{
				if (AIWorld *ai = logic.aiWorld())
				{
					ai->removeObjectFromPathfindMap(*obj); // RW 0x6E85FB
					ai->addObjectToPathfindMap(*obj);      // RW 0x6E85E9
				}
				// RW 0x858036 .. 0x85805E (lane BACKLOG2): moveObjectsForConstruction(the template, the position, the orientation, the controlling player)
				if (Player *owner = obj->getControllingPlayer())
				{
					ConstructionSite::moveObjectsForConstruction(logic, *static_cast<const ThingTemplate *>(obj->getTemplate()), *obj->getPosition(), obj->getOrientation(), *owner);
				}
				else
				{
					logic.reportError("GettingBuiltBehavior: wall segment " + std::to_string(obj->getID()) + " has no controlling player for RW 0x797465");
				}
			}
		}
		obj->attemptHealingFromSoleBenefactor(amount, obj, 2); // RW 0x85806F
		obj->setConstructionPercent(percentOfHealth(*body)); // RW 0x858074..0x858081
		// RW 0x85808D: unless rebuilding, the body's slot 0x94 (RW 0x8C1D53: RW 0x6903B6(object, damage state, + 0x24) then slot 0x2C) runs: not identified (stop S-653)
	}
	checkCompletion();
	return UPDATE_SLEEP_NONE;
}

void GettingBuiltBehavior::runNowThenSleep(UnsignedInt frames)
{
	update(); // RW 0x8574F0: the module's update interface slot 0 (its return value is not used)
	setWakeFrame(getObject(), (UpdateSleepTime)frames); // RW 0x850C32(object, frames): now + frames (0: this frame)
}

void GettingBuiltBehavior::addLinkedPiece(const Object &piece)
{
	for (const LinkedPiece &l : m_linked)
	{
		if (l.id == piece.getID())
		{
			return;
		}
	}
	m_linked.push_back(LinkedPiece{ piece.getID(), *piece.getPosition(), piece.getOrientation() });
}

void GettingBuiltBehavior::crc(StateHasher &h) const
{
	UpdateModule::crc(h);
	h.addFloat(m_spawnTimer);
	h.addU32(m_buildFrames);
	h.addBool(m_releaseBuilder);
	h.addBool(m_wasDead);
	h.addBool(m_constructing);
	h.addBool(m_completedOnce);
	h.addBool(m_healWeaponFired);
	h.addBool(m_rebuilding);
	h.addBool(m_forceComplete);
	h.addI32(m_pricePaid);
	h.addBool(m_workerSpawned);
	h.addBool(m_checkCompletion);
	h.addU32(m_healWeaponShots);
	h.addU32((std::uint32_t)m_linked.size());
	for (const LinkedPiece &l : m_linked)
	{
		h.addU32(l.id);
		h.addFloat(l.pos.x);
		h.addFloat(l.pos.y);
		h.addFloat(l.pos.z);
		h.addFloat(l.angle);
	}
}

// ---- BuildingBehavior ---------------------------------------------------------------------------------------------------------------
BuildingBehavior::BuildingBehavior(Thing *thing, const BuildingBehaviorModuleData *data)
	: UpdateModule(thing, data)
	, m_data(data)
{
	// RW 0x8592BE (ctor RW 0x85927B / BFME2 0x856217): setWakeFrame(object, 1)
	friend_setNextCallFrame(getObject()->logic().getFrame() + 1u);
}

// RW 0x85935C / BFME2 0x8562F8: the windows (night glow, fire) are the client's, but the module stays in the logic's update list: only a dead structure that is no
// PHANTOM_STRUCTURE leaves it (RW 0x859374 .. 0x859398)
UpdateSleepTime BuildingBehavior::update()
{
	static const int phantom = ObjectTemplateInfoBuilder::objectStatusIndex("PHANTOM_STRUCTURE"); // status 0x58
	if (phantom < 0)
	{
		throw std::logic_error("BuildingBehavior: the object status PHANTOM_STRUCTURE is not in the table");
	}
	const Object *us = getObject();
	return us->isEffectivelyDead() && !us->testStatus((unsigned)phantom) ? UPDATE_SLEEP_FOREVER : UPDATE_SLEEP_NONE;
}

void ConstructionModules::registerAll(ModuleFactory &modules)
{
	bindRuntime<FoundationAIUpdate, FoundationAIUpdateModuleData>(modules, "FoundationAIUpdate");
	bindRuntime<GettingBuiltBehavior, GettingBuiltBehaviorModuleData>(modules, "GettingBuiltBehavior");
	bindRuntime<BuildingBehavior, BuildingBehaviorModuleData>(modules, "BuildingBehavior");
}

void FoundationAIUpdate::crc(StateHasher &h) const
{
	UpdateModule::crc(h);
	h.addBool(m_firstUpdate);
}

// ---- lane SAVE-4b: the snapshots (OpenBFME native, S-4190: each class's fields in its crc's order) ---------------------------------------------------
void FoundationAIUpdate::xfer(Xfer &x)
{
	// saved: whether the first update is still to come (+ 0x2C, since version 2). A version 1 save was written by a module that had none: its plots keep the
	// occupants and keeps they were saved with
	XferVersion v{ 1, 2 };
	x.xferVersion(v);
	xferUpdateModule(x);
	if (v.current >= 2)
	{
		x.xferBool(&m_firstUpdate);
	}
	else
	{
		m_firstUpdate = false;
	}
}

void GettingBuiltBehavior::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	xferUpdateModule(x);
	x.xferReal(&m_spawnTimer);
	x.xferUnsignedInt(&m_buildFrames);
	x.xferBool(&m_releaseBuilder);
	x.xferBool(&m_wasDead);
	x.xferBool(&m_constructing);
	x.xferBool(&m_completedOnce);
	x.xferBool(&m_healWeaponFired);
	x.xferBool(&m_rebuilding);
	x.xferBool(&m_forceComplete);
	x.xferInt(&m_pricePaid);
	x.xferBool(&m_workerSpawned);
	x.xferBool(&m_checkCompletion);
	x.xferUnsignedInt(&m_healWeaponShots);
	SnapshotXfer::each(x, m_linked, 20, [&](LinkedPiece &l) {
		x.xferObjectID(&l.id);
		SnapshotXfer::coord3D(x, l.pos);
		x.xferReal(&l.angle);
	});
}

void BuildingBehavior::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	xferUpdateModule(x);
}
