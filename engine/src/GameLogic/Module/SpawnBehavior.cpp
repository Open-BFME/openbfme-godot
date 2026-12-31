// OpenBFME. GPL-3.0.
// See GameLogic/Module/SpawnBehavior.h for the sources and what is inference.

#include "GameLogic/Module/SpawnBehavior.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/GameCommon.h"
#include "Common/ModEngineFeatures.h"
#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/Thing/ModuleFactory.h"
#include "Common/Thing/ThingFactory.h"
#include "Common/Thing/ThingTemplate.h"
#include "GameLogic/AI/AIMove.h"
#include "GameLogic/BitFlags.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Construction.h"
#include "GameLogic/Damage.h"
#include "GameLogic/Economy.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/ExitInterface.h"
#include "GameLogic/Module/ProductionExitModules.h"
#include "GameLogic/Module/SlavedUpdate.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectFilterMatch.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SimMath.h"

#include <cstddef>
#include <stdexcept>

namespace
{
const char *const kStop =
	"[S-1425] SpawnBehavior (lane MOD-4): the spawning (RW 0x8633A4 / 0x862456 / 0x862B07), the orphan reclaim (RW 0x862A88 / 0x86255C), the deaths "
	"(RW 0x862DAB from Object::onDie RW 0x6938BD, RW 0x862865), onDelete, onDamage, ShareUpgrades and KillSpawnsBasedOnModelConditionState run; not ported: "
	"AggregateHealth (RW 0x862F4A), ExitByBudding (exit slot 3), Player::onUnitCreated's AIPlayer half (RW 0x6AA6A1, vslot 0x1C); "
	"PORT-198 ported the slot 3 / 4 / 5 / 6 / 8 / 10 / 12 orders and Player::onUnitCreated's skirmish-AI half (RW 0x6C77C9 -> RW 0x8F06FF); "
	"INFERENCE: the orphan search walks the logic's object list filtered to the player (RW 0x6ABABD walks its teams)";

const int kSpawnUpdateRate = LOGICFRAMES_PER_SECOND / 2; // RW 0xDE9008 (RW 0xBC5FF9: [0xD9F608] / 2)

int statusBit(const char *name)
{
	return ObjectTemplateInfoBuilder::objectStatusIndex(name);
}

const INITypeFlagListSpec kDamageTypeFlags = { TheDamageNames, 1 }; // RW 0x73A5C9: 1 << (type - 1) over RW 0xDA3960

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif
#define SB_OFF(m) (int)offsetof(SpawnBehaviorModuleData, m)
const FieldParse kSpawnDieMux[] = { // RW 0xC76BD8 (the data's + 0x2C)
	{ "DeathTypes", ParseDeathTypeFlags, nullptr, SB_OFF(m_dieMux.m_deathTypes) },
	{ "ExemptStatus", ParseObjectStatusMask, nullptr, SB_OFF(m_dieMux.m_exemptStatus) },
	{ "RequiredStatus", ParseObjectStatusMask, nullptr, SB_OFF(m_dieMux.m_requiredStatus) },
	{ "DamageAmountRequired", INI::parseReal, nullptr, SB_OFF(m_dieMux.m_damageAmountRequired) },
	{ "MinKillerAngle", INI::parseAngleReal, nullptr, SB_OFF(m_dieMux.m_minKillerAngle) },
	{ "MaxKillerAngle", INI::parseAngleReal, nullptr, SB_OFF(m_dieMux.m_maxKillerAngle) },
	{ nullptr, nullptr, nullptr, 0 },
};
void parseFadeInTime(INI *ini, void *instance, void *store, const void *userData)
{
	INI::parseUnsignedInt(ini, instance, store, userData);
	static_cast<SpawnBehaviorModuleData *>(instance)->m_fadeInTimeSpecified = true;
}

const FieldParse kSpawnBehavior[] = { // RW 0xC06498
	{ "SpawnNumber", INI::parseInt, nullptr, SB_OFF(m_spawnNumber) },
	{ "SpawnReplaceDelay", INI::parseDurationUnsignedInt, nullptr, SB_OFF(m_spawnReplaceDelay) },
	{ "OneShot", INI::parseBool, nullptr, SB_OFF(m_oneShot) },
	{ "CanReclaimOrphans", INI::parseBool, nullptr, SB_OFF(m_canReclaimOrphans) },
	{ "AggregateHealth", INI::parseBool, nullptr, SB_OFF(m_aggregateHealth) },
	{ "ExitByBudding", INI::parseBool, nullptr, SB_OFF(m_exitByBudding) },
	{ "SpawnTemplateName", INI::parseAsciiStringVectorAppend, nullptr, SB_OFF(m_spawnTemplateNames) },
	{ "SpawnedRequireSpawner", INI::parseBool, nullptr, SB_OFF(m_spawnedRequireSpawner) },
	{ "PropagateDamageTypesToSlavesWhenExisting", INI::parseTypeFlagList, &kDamageTypeFlags, SB_OFF(m_propagateDamageTypes) },
	{ "InitialBurst", INI::parseInt, nullptr, SB_OFF(m_initialBurst) },
	{ "RespectCommandLimit", INI::parseBool, nullptr, SB_OFF(m_respectCommandLimit) },
	{ "FadeInTime", parseFadeInTime, nullptr, SB_OFF(m_fadeInTime) },
	{ "KillSpawnsBasedOnModelConditionState", INI::parseBool, nullptr, SB_OFF(m_killSpawnsBasedOnModelConditionState) },
	{ "ShareUpgrades", INI::parseBool, nullptr, SB_OFF(m_shareUpgrades) },
	{ "SpawnInsideBuilding", INI::parseBool, nullptr, SB_OFF(m_spawnInsideBuilding) },
	{ nullptr, nullptr, nullptr, 0 },
};
#undef SB_OFF
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

// RW 0x66137C (this = the candidate): x87 (x - px)^2 + (y - py)^2 at PC24, left wide
double distSq2D(const Object &c, const Coord3D &p)
{
	const Coord3D *o = c.getPosition();
	const double dx = SimMath::pc24SubW((double)o->x, (double)p.x), dy = SimMath::pc24SubW((double)o->y, (double)p.y);
	return SimMath::pc24AddW(SimMath::pc24MulW(dy, dy), SimMath::pc24MulW(dx, dx));
}
} // namespace

unsigned SpawnBehaviorModuleData::fadeInFrames(SimulationProfile profile, bool structure, bool spawnPointExit) const
{
	// Enhanced-only: ease mounted defenders onto a structure's spawn bones. Use the 1 s
	// FadeInTime of guarded spawns in both editions. Preserve even an explicit zero.
	unsigned ms = m_fadeInTime;
	if (profile == SimulationProfile::Uber && !m_fadeInTimeSpecified && ms == 0 && structure && spawnPointExit &&
		m_spawnedRequireSpawner && m_killSpawnsBasedOnModelConditionState)
		ms = 1000;

	// RW 0x862C18 / BFME2 0x85FB68: unsigned milliseconds * 0.03f, then _ftol2.
	return SimMath::ftol2Low32(SimMath::pc24MulW((double)ms, (double)0.03f));
}

void SpawnBehaviorModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	// RW 0x6572BA: the upgrade mux (RW 0xC76AD8), the die mux (RW 0xC76BD8), the class's table (RW 0xC06498), in that order
	UpgradeModuleData::buildBaseFieldParse(p);
	p.add(kSpawnDieMux);
	p.add(kSpawnBehavior);
}

namespace
{
// lane MODS-3: edain-unchained.spawn-union's proxy (its 0xEDC045 .. 0xEDC402): each call re-walks the object's modules and reaches every
// SpawnBehavior; a bool answer is the OR of theirs
class SpawnBehaviorUnion final : public SpawnBehaviorInterface
{
public:
	Object *m_obj = nullptr;
	template <class F>
	bool each(F f) const
	{
		bool any = false;
		for (const std::unique_ptr<BehaviorModule> &m : m_obj->modules())
		{
			if (SpawnBehaviorInterface *s = dynamic_cast<SpawnBehaviorInterface *>(m.get()))
			{
				any = f(*s) || any;
			}
		}
		return any;
	}
	void onSpawnDeath(ObjectID deadSpawn, const DieModuleInterface::Event *info) override // slot 1 (0xEDC093)
	{
		each([&](SpawnBehaviorInterface &s) { s.onSpawnDeath(deadSpawn, info); return false; });
	}
	bool canAnySlavesAttack() const override { return each([](SpawnBehaviorInterface &s) { return s.canAnySlavesAttack(); }); } // slot 7 (0xEDC291)
	// slots 3 .. 6 of the edain-unchained proxy: each order reaches every SpawnBehavior, each getter answers the best of theirs (RW's priority is the
	// enum order: POSSIBLE and POSSIBLE_AFTER_MOVING return at once, INVALID_SHOT only when no module can attack)
	void orderSlavesToAttackTarget(Object *target, int maxShotsToFire, CommandSourceType source) override
	{
		each([&](SpawnBehaviorInterface &s) { s.orderSlavesToAttackTarget(target, maxShotsToFire, source); return false; });
	}
	void orderSlavesToAttackPosition(const Coord3D &pos, int maxShotsToFire, CommandSourceType source) override
	{
		each([&](SpawnBehaviorInterface &s) { s.orderSlavesToAttackPosition(pos, maxShotsToFire, source); return false; });
	}
	SpawnCanAttackResult canAnySlavesAttackSpecificTarget(int attackType, const Object *target, CommandSourceType source) const override
	{
		SpawnCanAttackResult best = SPAWN_ATTACKRESULT_NOT_POSSIBLE;
		each([&](SpawnBehaviorInterface &s) {
			const SpawnCanAttackResult r = s.canAnySlavesAttackSpecificTarget(attackType, target, source);
			if (r > best)
			{
				best = r;
			}
			return false;
		});
		return best;
	}
	SpawnCanAttackResult canAnySlavesUseWeaponAgainstTarget(int attackType, const Object *target, const Coord3D *pos,
	                                                   CommandSourceType source) const override
	{
		SpawnCanAttackResult best = SPAWN_ATTACKRESULT_NOT_POSSIBLE;
		each([&](SpawnBehaviorInterface &s) {
			const SpawnCanAttackResult r = s.canAnySlavesUseWeaponAgainstTarget(attackType, target, pos, source);
			if (r > best)
			{
				best = r;
			}
			return false;
		});
		return best;
	}
	// slot 8 (SCRIPT-4's orderSlavesToGoIdle; merge queue q24: reaches every SpawnBehavior as the proxy's other void slots do; its address in the proxy is not read)
	void orderSlavesToGoIdle(CommandSourceType source) override { each([&](SpawnBehaviorInterface &s) { s.orderSlavesToGoIdle(source); return false; }); }
	void stopSpawning() override { each([](SpawnBehaviorInterface &s) { s.stopSpawning(); return false; }); }                 // slot 9 (0xEDC316)
	void reEnslaveSpawns() override { each([](SpawnBehaviorInterface &s) { s.reEnslaveSpawns(); return false; }); }           // slot 10
	bool isSpawnerActive() const override { return each([](SpawnBehaviorInterface &s) { return s.isSpawnerActive(); }); }     // slot 11 (0xEDC384)
	void reclaimDueOrphans() override { each([](SpawnBehaviorInterface &s) { s.reclaimDueOrphans(); return false; }); }       // slot 12 (0xEDC3CC)
};
} // namespace

SpawnBehaviorInterface *SpawnBehaviorInterface::of(Object &obj)
{
	SpawnBehaviorInterface *first = nullptr;
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules()) // RW 0x68C3A3: behaviour slot 0x78 of each module
	{
		if (SpawnBehaviorInterface *s = dynamic_cast<SpawnBehaviorInterface *>(m.get()))
		{
			if (!first)
			{
				first = s;
				if (!ModEngineFeatures::has(ModEngineFeature::EdainUnchainedSpawnUnion))
				{
					return s;
				}
				continue;
			}
			// lane MODS-3: edain-unchained.spawn-union (its lookup 0xEDC444): a second spawner gives a proxy over all of them, from a ring of 8 (every
			// caller uses it at once)
			static thread_local SpawnBehaviorUnion ring[8];
			static thread_local unsigned at = 0;
			at = (at + 1) & 7;
			ring[at].m_obj = &obj;
			return &ring[at];
		}
	}
	return first;
}

// RW 0x862A4E (BFME2 decomp SpawnBehavior_canAnySlavesAttack.cpp, tier A; lane DECOMP-3): the first spawn, in list order, that resolves and is able to attack
// (Object::isAbleToAttack RW 0x691269)
bool SpawnBehavior::canAnySlavesAttack() const
{
	for (ObjectID id : m_spawnIDs)
	{
		const Object *o = getObject()->logic().findObjectByID(id);
		if (o && o->isAbleToAttack())
		{
			return true;
		}
	}
	return false;
}

// RW 0x863850 (lane SCRIPT-4): the slave list in order; each one found (RW 0x449681) with an AI (+ 0x260) idles with the group's source (RW 0x5E821A)
void SpawnBehavior::orderSlavesToGoIdle(CommandSourceType source)
{
	const std::vector<ObjectID> ids(m_spawnIDs.begin(), m_spawnIDs.end());
	for (ObjectID id : ids)
	{
		Object *o = getObject()->logic().findObjectByID(id);
		if (o && o->getAIUpdateInterface())
		{
			o->getAIUpdateInterface()->aiIdle(source);
		}
	}
}

// RW 0x8637BE (slot 3, DONOR BFME2 SpawnBehavior_orderSlavesToAttackTarget.cpp 0x46070E): the spawn list in order, each id resolved through
// GameLogic::findObjectByID (RW 0x449681), the AI read at Object + 0x260 and called through its command half at + 0x20 (RW 0x771380):
// aiForceAttackObject(target, maxShotsToFire, source). No alive flag and no weapon eligibility test: those live in the AI's own command gate.
void SpawnBehavior::orderSlavesToAttackTarget(Object *target, int maxShotsToFire, CommandSourceType source)
{
	const std::vector<ObjectID> ids(m_spawnIDs.begin(), m_spawnIDs.end());
	for (ObjectID id : ids)
	{
		if (Object *o = getObject()->logic().findObjectByID(id); o && o->getAIUpdateInterface())
		{
			o->getAIUpdateInterface()->aiForceAttackObject(target, source, maxShotsToFire);
		}
	}
}

// RW 0x863807 (slot 4, from AIGroup::groupAttackPosition RW 0x772369): the same walk with aiAttackPosition (RW 0x6961F1)
void SpawnBehavior::orderSlavesToAttackPosition(const Coord3D &pos, int maxShotsToFire, CommandSourceType source)
{
	const std::vector<ObjectID> ids(m_spawnIDs.begin(), m_spawnIDs.end());
	for (ObjectID id : ids)
	{
		if (Object *o = getObject()->logic().findObjectByID(id); o && o->getAIUpdateInterface())
		{
			o->getAIUpdateInterface()->aiAttackPosition(pos, maxShotsToFire, source);
		}
	}
}

namespace
{
// RW 0x6C91F7 / 0x6C9207: UNATTACKABLE is refused for every attacker; the rest is the port's bool ObjectWeapons::canAttackObject,
// which stands in for RW's four answer codes (S-286).
SpawnCanAttackResult spawnWeaponAnswer(const Object &spawn, int attackType, const Object *target, CommandSourceType source)
{
	if (!target || !spawn.getWeapons())
	{
		return SPAWN_ATTACKRESULT_NOT_POSSIBLE;
	}
	if (target->isKindOf((unsigned)CombatNames::kinds().unattackable) ||
	    target->testStatus((unsigned)CombatNames::statuses().unattackable))
	{
		return SPAWN_ATTACKRESULT_NOT_POSSIBLE;
	}
	// RW 0x8629B4 / 0x862A0F pass the caller's attack type on to RW 0x68D6A6 / 0x68B5FA; only the forced types (1, 9) skip the
	// relationship veto (ZH Object::getAbleToAttackSpecificObject, isForcedAttack). MERGEQ-63 port fix: was always forced.
	const bool forced = attackType == SPAWN_ATTACK_NEW_TARGET_FORCED || attackType == SPAWN_ATTACK_CONTINUED_FORCED;
	return spawn.getWeapons()->canAttackObject(*target, source, forced) ? SPAWN_ATTACKRESULT_POSSIBLE
	                                                                 : SPAWN_ATTACKRESULT_NOT_POSSIBLE;
}
} // namespace

// RW 0x862990 (slot 5) / 0x8629ED (slot 6), DONOR BFME2 SpawnBehavior_getCanAnySlavesAttackSpecificTarget.cpp 0x45F8E0 and
// SpawnBehavior_getCanAnySlavesUseWeaponAgainstTarget.cpp 0x45F93D: ask every resolved spawn's weapons (RW 0x68D6A6 / 0x68B5FA);
// POSSIBLE (3) / POSSIBLE_AFTER_MOVING (2) answer at once (RW 0x8629CC / 0x862A2D), INVALID_SHOT (1) is remembered (RW 0x8629D3 / 0x862A34)
// and returned only when no spawn can attack (RW 0x8629E0 / 0x862A41).
SpawnCanAttackResult SpawnBehavior::canAnySlavesAttackSpecificTarget(int attackType, const Object *target, CommandSourceType source) const
{
	bool invalidShot = false;
	for (ObjectID id : m_spawnIDs)
	{
		Object *o = getObject()->logic().findObjectByID(id);
		if (!o || !o->getWeapons())
		{
			continue;
		}
		const SpawnCanAttackResult r = spawnWeaponAnswer(*o, attackType, target, source);
		if (r >= SPAWN_ATTACKRESULT_POSSIBLE_AFTER_MOVING)
		{
			return SPAWN_ATTACKRESULT_POSSIBLE;
		}
		if (r == SPAWN_ATTACKRESULT_INVALID_SHOT)
		{
			invalidShot = true;
		}
	}
	return invalidShot ? SPAWN_ATTACKRESULT_INVALID_SHOT : SPAWN_ATTACKRESULT_NOT_POSSIBLE;
}

SpawnCanAttackResult SpawnBehavior::canAnySlavesUseWeaponAgainstTarget(int attackType, const Object *target, const Coord3D *pos,
                                                                 CommandSourceType source) const
{
	bool invalidShot = false;
	for (ObjectID id : m_spawnIDs)
	{
		Object *o = getObject()->logic().findObjectByID(id);
		if (!o || !o->getWeapons())
		{
			continue;
		}
		// The port's bool eligibility test is asked about the victim; RW's ground form chooses a bombard weapon for the point.
		const SpawnCanAttackResult r = spawnWeaponAnswer(*o, attackType, target, source);
		if (r >= SPAWN_ATTACKRESULT_POSSIBLE_AFTER_MOVING)
		{
			return SPAWN_ATTACKRESULT_POSSIBLE;
		}
		if (r == SPAWN_ATTACKRESULT_INVALID_SHOT)
		{
			invalidShot = true;
		}
	}
	return invalidShot ? SPAWN_ATTACKRESULT_INVALID_SHOT : SPAWN_ATTACKRESULT_NOT_POSSIBLE;
}

// RW 0x862E4F (slot 10, caller GettingBuiltBehavior RW 0x8569CA / RW 0x8569D7): every resolved spawn walks its behaviour list (RW 0x68C3A3 is
// not needed here: the port's SlavedUpdateInterface::of is the same slot 0x68) and the first SlavedUpdate is re-enslaved to the spawner
// (RW 0x8A510B). No new simulation state: this rewrites the slave's producer, which already has xfer and crc.
void SpawnBehavior::reEnslaveSpawns()
{
	Object *spawner = getObject();
	for (ObjectID id : m_spawnIDs)
	{
		Object *o = spawner->logic().findObjectByID(id);
		if (o)
		{
			if (SlavedUpdateInterface *s = SlavedUpdateInterface::of(*o))
			{
				s->onEnslave(spawner);
			}
		}
	}
}

void SpawnBehaviorInterface::notifyProducerOfDeath(Object &dead, const DieModuleInterface::Event &info)
{
	// RW 0x6938BD: the producer (+ 0x78) found by id; its spawn interface's onSpawnDeath. Without one the producer's contain's horde interface slot 0x34 is
	// told (HordeContain's member death: COMBAT-1 removes a dead member from its horde in Object::friend_onDie)
	Object *producer = dead.logic().findObjectByID(dead.getProducerID());
	if (!producer)
	{
		return;
	}
	if (SpawnBehaviorInterface *s = SpawnBehaviorInterface::of(*producer))
	{
		s->onSpawnDeath(dead.getID(), &info);
	}
}

SpawnBehavior::Stats &SpawnBehavior::stats()
{
	static thread_local Stats s;
	return s;
}

SpawnBehavior::SpawnBehavior(Thing *thing, const SpawnBehaviorModuleData *data)
	: UpdateModule(thing, data)
	, UpgradeMux(thing->asObject(), data)
	, m_data(data)
{
	// RW 0x862606
	m_oneShotCountdown = data->m_oneShot ? data->m_spawnNumber : -1;
	m_initialBurstTimes = data->m_initialBurst;
	m_aggregateHealth = data->m_aggregateHealth;
}

bool SpawnBehavior::shouldTryToSpawn()
{
	// RW 0x862456
	if (!m_active)
	{
		return false;
	}
	Object *obj = getObject();
	static const int kReconstructing = statusBit("RECONSTRUCTING"), kUnderConstruction = statusBit("UNDER_CONSTRUCTION"), kSold = statusBit("SOLD");
	static const int kJustBuilt = Construction::modelConditionIndex("JUST_BUILT");
	if (m_data->m_oneShot && obj->testStatus((unsigned)kReconstructing))
	{
		stopSpawning(); // spawn interface slot 9
		return false;
	}
	if (obj->testStatus((unsigned)kUnderConstruction) || obj->testStatus((unsigned)kSold) || obj->testModelCondition(kJustBuilt))
	{
		return false;
	}
	return !obj->isEffectivelyDead(); // + 0x458 bit 0
}

Object *SpawnBehavior::findClosestOrphan()
{
	// RW 0x86255C
	Object *obj = getObject();
	GameLogic &logic = obj->logic();
	const Player *player = obj->getControllingPlayer();
	static const int kBurningDeath = Construction::modelConditionIndex("BURNINGDEATH"); // model condition 0x220
	Object *best = nullptr;
	double bestDist = 100000000.0; // RW 0xC58D30
	std::string previous;
	for (const std::string &name : m_data->m_spawnTemplateNames)
	{
		if (name == previous)
		{
			continue; // RW 0x8625A6: a name equal to the one before is not searched again
		}
		previous = name;
		const ThingTemplate *tt = logic.things().findTemplate(name); // RW 0x6D1305
		for (Object *c = logic.getFirstObject(); c; c = c->getNextObject()) // RW 0x6ABABD with RW 0x8623F9 (INFERENCE: the logic's list, S-1425)
		{
			if (c->getControllingPlayer() != player || !tt || !ObjectFilterMatch::isEquivalentTo(c->getTemplate(), tt)) // RW 0x73D5C2
			{
				continue;
			}
			if (c->getProducerID() != INVALID_ID || c->testModelCondition(kBurningDeath))
			{
				continue;
			}
			const double d = distSq2D(*c, *obj->getPosition());
			if (d < bestDist) // fcompi: the best above the distance
			{
				best = c;
				bestDist = (double)SimMath::fstpDword(d); // fst dword, then the float is kept
			}
		}
	}
	return best;
}

bool SpawnBehavior::reclaimOrphan()
{
	// RW 0x862A88
	Object *obj = getObject();
	if (!m_data->m_canReclaimOrphans)
	{
		return false;
	}
	Object *orphan = findClosestOrphan();
	if (!orphan)
	{
		return false;
	}
	orphan->setProducer(obj); // RW 0x68B6A1
	if (SlavedUpdateInterface *s = SlavedUpdateInterface::of(*orphan))
	{
		s->onEnslave(obj);
	}
	m_spawnIDs.push_back(orphan->getID());
	++stats().reclaimed;
	return true;
}

bool SpawnBehavior::createSpawn()
{
	// RW 0x862B07
	Object *obj = getObject();
	GameLogic &logic = obj->logic();
	ExitInterface *exit = obj->getObjectExitInterface(); // RW 0x68BB14
	if (!exit)
	{
		++stats().refusedNoExit;
		return false;
	}
	const ExitDoorType door = exit->reserveDoorForExit(nullptr, nullptr); // exit slot 1 (0, 0)
	if (door == DOOR_NONE_AVAILABLE)
	{
		return false;
	}
	if (m_data->m_spawnTemplateNames.empty())
	{
		logic.reportError("SpawnBehavior: " + obj->getTemplate()->getName() + " has no SpawnTemplateName");
		return false;
	}
	const ThingTemplate *tt = logic.things().findTemplate(m_data->m_spawnTemplateNames[m_nextTemplateName]); // RW 0x6D1305
	Player *player = obj->getControllingPlayer();
	if (m_data->m_respectCommandLimit && tt && player)
	{
		// RW 0x6A7F6A(1): the limit minus the usage (32-bit), against the template's CommandPoints (+ 0x628)
		const int cost = (int)Economy::templateInt(*tt, "CommandPoints");
		const int available = (int)((unsigned)logic.economy().commandPointLimit(*player) - (unsigned)player->commandPoints().getUsage());
		if (available < cost)
		{
			++stats().refusedCommandLimit;
			return false; // the reserved door is kept (as retail: no unreserve on this path)
		}
	}
	if (!tt)
	{
		logic.reportError("SpawnBehavior: no template " + m_data->m_spawnTemplateNames[m_nextTemplateName]);
		return false;
	}
	Object *spawn = logic.newObject(tt, obj->getTeam(), ObjectStatusMaskType{}); // RW 0x6D165E
	if (!spawn)
	{
		logic.reportError("SpawnBehavior: newObject made nothing for " + tt->getName());
		return false;
	}
	// PORT-198: RW 0x862BB8 .. 0x862BC5: the new spawn's controlling player (RW 0x68B678) is told Player::onUnitCreated(spawner, spawn)
	// (RW 0x6AA688), which forwards to its skirmish AI (RW 0x6C77C9 -> RW 0x8F06FF(..., 0)) and, in retail, to the player's AIPlayer
	// (not ported, S-1425). This is before the exit reservation (RW 0x862BCA) and the drawable fade (RW 0x862BE5).
	if (Player *spawnPlayer = spawn->getControllingPlayer())
	{
		spawnPlayer->onUnitCreated(obj, spawn);
	}
	if (m_data->m_spawnInsideBuilding)
	{
		if (AIUpdateInterface *ai = spawn->getAIUpdateInterface())
		{
			ai->mover().ignoreObstacle(obj->getID()); // RW 0x66831A
		}
	}
	// RW 0x670AA2 / BFME2 0x6707A8: zero is immediately visible. This affects only
	// the new drawable, never the exit reservation, attack readiness or spawn time.
	if (ObjectClientHooks *client = logic.clientHooks())
	{
		const unsigned frames = m_data->fadeInFrames(logic.simulationProfile(), obj->isKindOfName("STRUCTURE"),
			dynamic_cast<const SpawnPointProductionExitUpdate *>(exit) != nullptr);
		if (frames != 0)
			client->fadeIn(*spawn, frames);
	}
	if (++m_nextTemplateName >= m_data->m_spawnTemplateNames.size())
	{
		m_nextTemplateName = 0;
	}
	spawn->setProducer(obj); // RW 0x68B6A1
	if (SlavedUpdateInterface *s = SlavedUpdateInterface::of(*spawn))
	{
		s->onEnslave(obj);
	}
	m_spawnIDs.push_back(spawn->getID());
	if (!m_data->m_exitByBudding)
	{
		exit->exitObjectViaDoor(spawn, door); // exit slot 2
	}
	else
	{
		++stats().unported; // ExitByBudding (exit slot 3, the initial burst through the producer's exit): no retail use
		logic.noteStop(kStop);
		exit->exitObjectViaDoor(spawn, door);
	}
	if (m_data->m_oneShot)
	{
		--m_oneShotCountdown;
	}
	m_spawnCount = m_spawnCount == -1 ? 1 : m_spawnCount + 1;
	++stats().spawned;
	return true;
}

UpdateSleepTime SpawnBehavior::update()
{
	// RW 0x8633A4
	Object *obj = getObject();
	GameLogic &logic = obj->logic();
	if (m_aggregateHealth)
	{
		++stats().unported; // RW 0x862F4A: no retail object sets AggregateHealth
		logic.noteStop(kStop);
	}
	if (m_data->m_activationMask.any() && !isAlreadyUpgraded()) // the upgrade mux (+ 0x30) slot 0
	{
		return UPDATE_SLEEP_NONE;
	}
	if (m_data->m_shareUpgrades)
	{
		for (ObjectID id : m_spawnIDs)
		{
			Object *s = logic.findObjectByID(id);
			if (s && !(obj->getUpgradeMask() == s->getUpgradeMask()))
			{
				s->friend_orUpgradeMask(obj->getUpgradeMask()); // RW 0x68CC6C
				s->updateUpgradeModules();                     // RW 0x6936FE
			}
		}
	}
	if (!m_initialized)
	{
		m_initialized = true;
		const bool hasProducer = obj->getProducerID() != INVALID_ID; // + 0x78
		int burst = m_initialBurstTimes;
		for (int i = 0; i < m_data->m_spawnNumber; ++i)
		{
			if (m_data->m_initialBurst < 1)
			{
				m_replacementFrames.push_back((unsigned)i);
			}
			else
			{
				if (hasProducer && burst > 0)
				{
					--burst; // a local count only (RW 0x863493)
				}
				m_replacementFrames.push_back(hasProducer ? 1u : 0u);
			}
		}
	}
	if (--m_framesToWait < 1)
	{
		m_framesToWait = kSpawnUpdateRate;
		if (shouldTryToSpawn())
		{
			const unsigned now = logic.getFrame();
			for (auto it = m_replacementFrames.begin(); it != m_replacementFrames.end();)
			{
				if (*it < now && (reclaimOrphan() || createSpawn()))
				{
					it = m_replacementFrames.erase(it);
				}
				else
				{
					++it;
				}
			}
			if (m_data->m_oneShot && m_oneShotCountdown < 1)
			{
				stopSpawning();
			}
			if (m_data->m_killSpawnsBasedOnModelConditionState)
			{
				// RW 0x86356C: stopped after the one try; lane DECOMP-3: a try that made nothing (no free exit door: e.g. a SpawnPoint exit without bones) leaves the
				// spawner empty for good
				if (m_spawnIDs.empty() && !m_replacementFrames.empty())
				{
					logic.noteStop("[S-3800] SpawnBehavior of " + obj->getTemplate()->getName() + ": KillSpawnsBasedOnModelConditionState stopped the spawner after "
						"one try that made no spawn (its exit had no free door: no spawn bones, or no bone provider, S-209); it stays empty");
				}
				stopSpawning();
			}
		}
	}
	return UPDATE_SLEEP_NONE;
}

// lane BACKLOG4: RW 0x86327C (spawn interface slot 12)
void SpawnBehavior::reclaimDueOrphans()
{
	const unsigned now = getObject()->logic().getFrame();
	for (auto it = m_replacementFrames.begin(); it != m_replacementFrames.end();)
	{
		if (now > *it && reclaimOrphan()) // RW 0x863295 .. 0x8632A2
		{
			it = m_replacementFrames.erase(it);
		}
		else
		{
			++it;
		}
	}
}

void SpawnBehavior::onSpawnDeath(ObjectID deadSpawn, const DieModuleInterface::Event *info)
{
	// RW 0x862DAB
	for (auto it = m_spawnIDs.begin(); it != m_spawnIDs.end(); ++it)
	{
		if (*it != deadSpawn)
		{
			continue;
		}
		Object *obj = getObject();
		GameLogic &logic = obj->logic();
		m_replacementFrames.push_back(m_data->m_spawnReplaceDelay + logic.getFrame());
		m_spawnIDs.erase(it);
		++stats().spawnDeaths;
		if (--m_spawnCount == 0 && m_aggregateHealth)
		{
			if (info)
			{
				if (Object *killer = logic.findObjectByID(info->sourceId))
				{
					killer->scoreTheKill(*obj, 1); // RW 0x6955BC
				}
			}
			obj->kill(DAMAGE_UNRESISTABLE, 0); // RW 0x862E43: kill(8, 0)
		}
		return;
	}
}

void SpawnBehavior::onDie(const DieModuleInterface::Event &event)
{
	// RW 0x862865
	Object *obj = getObject();
	if (!m_data->m_dieMux.isDieApplicable(*obj, event)) // RW 0x8D29A9
	{
		return;
	}
	GameLogic &logic = obj->logic();
	const std::list<ObjectID> ids = m_spawnIDs;
	for (ObjectID id : ids)
	{
		if (Object *s = logic.findObjectByID(id))
		{
			if (SlavedUpdateInterface *si = SlavedUpdateInterface::of(*s))
			{
				si->onSlaverDie(&event);
			}
			s->setProducer(nullptr); // RW 0x68B6A1(0)
		}
	}
	if (m_data->m_spawnedRequireSpawner)
	{
		for (ObjectID id : ids)
		{
			Object *s = logic.findObjectByID(id);
			if (s && !s->isEffectivelyDead())
			{
				s->kill(DAMAGE_UNRESISTABLE, 0); // RW 0x86291C: kill(8, 0)
			}
		}
	}
}

void SpawnBehavior::onDelete()
{
	// RW 0x86280D
	if (!m_data->m_spawnedRequireSpawner)
	{
		return;
	}
	GameLogic &logic = getObject()->logic();
	const std::list<ObjectID> ids = m_spawnIDs;
	for (ObjectID id : ids)
	{
		Object *s = logic.findObjectByID(id);
		if (s)
		{
			s->setProducer(nullptr); // RW 0x68B6A1(0)
			if (!s->isEffectivelyDead())
			{
				logic.destroyObject(s); // RW 0x62BBAB
			}
		}
	}
}

void SpawnBehavior::onDamage(const DamageInfo &info)
{
	// RW 0x862EA3
	GameLogic &logic = getObject()->logic();
	const std::list<ObjectID> ids = m_spawnIDs;
	for (ObjectID id : ids)
	{
		if (Object *s = logic.findObjectByID(id))
		{
			if (SlavedUpdateInterface *si = SlavedUpdateInterface::of(*s))
			{
				si->onSlaverDamage(info); // slaved slot 3
			}
		}
	}
}

void SpawnBehavior::killSpawns(int count)
{
	// RW 0x863225: nothing when count is above the spawn count or the count is 0; else the first `count` live spawns of the list die
	if (count > m_spawnCount || m_spawnCount == 0)
	{
		return;
	}
	GameLogic &logic = getObject()->logic();
	int killed = 0;
	const std::list<ObjectID> ids = m_spawnIDs;
	for (ObjectID id : ids)
	{
		Object *s = logic.findObjectByID(id);
		if (s && !s->isEffectivelyDead())
		{
			s->kill(DAMAGE_UNRESISTABLE, 0); // RW 0x863265: kill(8, 0)
			if (++killed == count)
			{
				return;
			}
		}
	}
}

void SpawnBehavior::onBodyDamageStateChange(const DamageInfo *, BodyDamageType oldState, BodyDamageType newState)
{
	// RW 0x863585
	if (!m_data->m_killSpawnsBasedOnModelConditionState)
	{
		return;
	}
	const int count = m_spawnCount;
	if (oldState == BODY_PRISTINE)
	{
		if (newState == BODY_DAMAGED)
		{
			killSpawns(count / 3);
		}
	}
	else if (oldState == BODY_DAMAGED)
	{
		if (newState == BODY_REALLYDAMAGED)
		{
			killSpawns(count / 2);
		}
		else if (newState == BODY_PRISTINE)
		{
			for (int n = m_data->m_spawnNumber - count; n > 0; --n)
			{
				createSpawn();
			}
		}
	}
	else if (oldState == BODY_REALLYDAMAGED && newState == BODY_DAMAGED)
	{
		for (int n = (m_data->m_spawnNumber - count) / 2; n > 0; --n)
		{
			createSpawn();
		}
	}
}

void SpawnBehavior::crc(StateHasher &h) const
{
	UpdateModule::crc(h);
	crcMux(h);
	h.addI32(m_oneShotCountdown);
	h.addI32(m_framesToWait);
	h.addU32((std::uint32_t)m_replacementFrames.size());
	for (unsigned f : m_replacementFrames)
	{
		h.addU32(f);
	}
	h.addU32((std::uint32_t)m_spawnIDs.size());
	for (ObjectID id : m_spawnIDs)
	{
		h.addU32((std::uint32_t)id);
	}
	h.addBool(m_active);
	h.addBool(m_aggregateHealth);
	h.addBool(m_initialized);
	h.addI32(m_spawnCount);
	h.addI32(m_selfTaskingSpawnCount);
	h.addI32(m_initialBurstTimes);
	h.addU32((std::uint32_t)m_nextTemplateName);
}

void SpawnBehavior::registerClass(ModuleFactory &modules)
{
	const char *name = "SpawnBehavior";
	modules.bindTypedData<SpawnBehaviorModuleData>(name, MODULETYPE_BEHAVIOR);
	modules.bindModuleProc(name, MODULETYPE_BEHAVIOR, [name](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
		const SpawnBehaviorModuleData *typed = dynamic_cast<const SpawnBehaviorModuleData *>(data);
		if (!typed)
		{
			throw std::logic_error(std::string(name) + ": the module data is not typed");
		}
		return std::make_unique<SpawnBehavior>(thing, typed);
	});
}

std::vector<std::string> SpawnBehavior::stopLines()
{
	return { kStop };
}

// ---- lane SAVE-4b: the snapshot (OpenBFME native, S-4190: the crc's fields; retail's SpawnBehavior::xfer RW 0x863636 (1, 3) carries the same lists) ----
void SpawnBehavior::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	xferUpdateModule(x);
	xferMux(x);
	x.xferInt(&m_oneShotCountdown);
	x.xferInt(&m_framesToWait);
	SnapshotXfer::each(x, m_replacementFrames, 4, [&](unsigned &f) { x.xferUnsignedInt(&f); });
	SnapshotXfer::ids(x, m_spawnIDs);
	x.xferBool(&m_active);
	x.xferBool(&m_aggregateHealth);
	x.xferBool(&m_initialized);
	x.xferInt(&m_spawnCount);
	x.xferInt(&m_selfTaskingSpawnCount);
	x.xferInt(&m_initialBurstTimes);
	std::uint32_t next = x.isLoading() ? 0 : (std::uint32_t)m_nextTemplateName;
	x.xferUnsignedInt(&next);
	if (next != 0 && next >= m_data->m_spawnTemplateNames.size())
	{
		throw XferException("a spawn behaviour's next template " + std::to_string(next) + " is not one of its " + std::to_string(m_data->m_spawnTemplateNames.size())
			+ " SpawnTemplateName entries");
	}
	m_nextTemplateName = next;
}
