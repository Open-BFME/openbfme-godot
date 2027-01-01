// OpenBFME. GPL-3.0.
// Ring, body, deterministic weather, stealth broadcast, spawned conditions and eldest-module ports.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "RetailTestMount.h"
#include "Common/GameState.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Module/InvisibilityModules.h"
#include "GameLogic/Module/LogicModules.h"
#include "GameLogic/Module/RingBodyEldestModules.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Object/RetailObjectWorld.h"
#include "GameLogic/ObjectCreationList.h"

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <vector>

namespace
{
const char kRingBodyObjects[] =
	"Object RingBodyMarker\n"
	"  KindOf = INFANTRY\n"
	"  Body = ActiveBody BodyTag\n"
	"    MaxHealth = 20\n"
	"  End\n"
	"End\n"
	"Object RingBodySpawner\n"
	"  KindOf = INFANTRY\n"
	"  Body = ActiveBody BodyTag\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"End\n"
	"Object RingBodyCreated\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  Body = ActiveBody BodyTag\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  Behavior = SpawnedModelConditionCreate ModuleTag_Spawner\n"
	"    SpawnerTrigger = UNIT:RingBodySpawner:NEWMODELCONDITION:USER_1:SPAWNERMODELCONDITION:USER_2\n"
	"  End\n"
	"End\n"
	"Object RingBodyRingOwner\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  Body = ActiveBody BodyTag\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  Behavior = StealthUpdate ModuleTag_Stealth\n"
	"    InnateStealth = Yes\n"
	"    StartsActive = Yes\n"
	"    RingAnimTimeOn = 200\n"
	"  End\n"
	"  Behavior = OneRingPenaltyUpdate ModuleTag_Ring\n"
	"    SpecialObjectName = RingBodyMarker\n"
	"    RingTimeBeforeSpawning = 0\n"
	"    TimeSpentRoamingAround = 0\n"
	"    TimeRingPowerSuppressed = 400\n"
	"    StartingDistanceFromMe = 16.0\n"
	"    TimeFrozenFromPenalty = 200\n"
	"    DiscoveredSound = NoSound\n"
	"  End\n"
	"End\n"
	"Object RingBodyOathTarget\n"
	"  KindOf = INFANTRY\n"
	"  Body = OathbreakerBody BodyTag\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"End\n"
	"Object RingBodyHero\n"
	"  KindOf = INFANTRY HERO\n"
	"  Body = ActiveBody BodyTag\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"End\n"
	"Object RingBodyWorker\n"
	"  KindOf = INFANTRY\n"
	"  Body = ActiveBody BodyTag\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"End\n"
	"Object RingBodyFreeLife\n"
	"  KindOf = INFANTRY\n"
	"  Body = FreeLifeBody BodyTag\n"
	"    MaxHealth = 100\n"
	"    FreeLifeHealthPercent = 25%\n"
	"    FreeLifeTime = 4000\n"
	"    FreeLifeInvincible = Yes\n"
	"    FreeLifeAnimAndDuration = AnimState:USER_1 AnimTime:600 TriggerTime:200\n"
	"    FreeLifePrerequisiteUpgrade = Upgrade_X\n"
	"  End\n"
	"End\n"
	"Object RingBodyRain\n"
	"  KindOf = STRUCTURE\n"
	"  Body = ActiveBody BodyTag\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  WeaponSet\n"
	"    Conditions = None\n"
	"    Weapon = PRIMARY SwordWeapon\n"
	"  End\n"
	"  Behavior = RainOfFireUpdate ModuleTag_Rain\n"
	"    StartRainTime = 0\n"
	"    DarknessFadeTime = 400\n"
	"    RainEmitterHeight = 120.0\n"
	"    DarknessLevel = 0.25\n"
	"    JitterRadius = 4.0\n"
	"    DPSMin = 10.0\n"
	"    DPSMax = 10.0\n"
	"    DPSRampupTime = 400\n"
	"    RainOffset = X:0.0 Y:2.0\n"
	"  End\n"
	"End\n"
	"Object RingBodyRainNoJitter\n"
	"  KindOf = STRUCTURE\n"
	"  Body = ActiveBody BodyTag\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  WeaponSet\n"
	"    Conditions = None\n"
	"    Weapon = PRIMARY SwordWeapon\n"
	"  End\n"
	"  Behavior = RainOfFireUpdate ModuleTag_Rain\n"
	"    StartRainTime = 0\n"
	"    DarknessFadeTime = 400\n"
	"    RainEmitterHeight = 120.0\n"
	"    DarknessLevel = 0.25\n"
	"    JitterRadius = 0.0\n"
	"    DPSMin = 10.0\n"
	"    DPSMax = 10.0\n"
	"    DPSRampupTime = 400\n"
	"    RainOffset = X:0.0 Y:2.0\n"
	"  End\n"
	"End\n"
	"Object RingBodyBroadcast\n"
	"  KindOf = STRUCTURE\n"
	"  Body = ActiveBody BodyTag\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  Behavior = BroadcastStealthUpdate ModuleTag_Broadcast\n"
	"    AllowKindOf = INFANTRY\n"
	"    Radius = 100.0\n"
	"    DelayBetweenUpdates = 0\n"
	"    PersistantConditions = MOVING\n"
	"  End\n"
	"End\n"
	"Object RingBodyStealthTarget\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  Body = ActiveBody BodyTag\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  Behavior = StealthUpdate ModuleTag_Stealth\n"
	"    StealthForbiddenConditions = ATTACKING MOVING\n"
	"  End\n"
	"End\n"
	"Object RingBodyEldest\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  Body = ActiveBody BodyTag\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  Behavior = CreateObjectDieIfEldestKindof ModuleTag_Die\n"
	"    CreationList = OCL_RingBodyOnDie\n"
	"    ObjectFilter = ANY +INFANTRY\n"
	"  End\n"
	"  Behavior = StatusBitsUpgradeIfEldestKindof ModuleTag_Status\n"
	"    TriggeredBy = Upgrade_X\n"
	"    StatusToSet = UNSELECTABLE\n"
	"    ObjectFilter = ANY +INFANTRY\n"
	"  End\n"
	"End\n";

const char kRingBodyOcl[] =
	"ObjectCreationList OCL_RingBodyOnDie\n"
	"  CreateObject\n"
	"    ObjectNames = RingBodyMarker\n"
	"    Count = 1\n"
	"  End\n"
	"End\n"
	"ObjectCreationList OCL_RingBodySpawned\n"
	"  CreateObject\n"
	"    ObjectNames = RingBodyCreated\n"
	"    Count = 1\n"
	"    StartingConditions = USER_3\n"
	"    Disposition = SPAWNED_MODELCONDITION_TRIGGER\n"
	"  End\n"
	"End\n";

struct OclGuard
{
	ObjectCreationListStore *previous = TheObjectCreationListStore;
	explicit OclGuard(ObjectCreationListStore &store) { TheObjectCreationListStore = &store; }
	~OclGuard() { TheObjectCreationListStore = previous; }
};

void roundTrip(Module &module)
{
	StateHasher before;
	module.crc(before);
	XferSave save;
	module.xfer(save);
	REQUIRE(!save.data().empty());
	XferLoad load(save.data());
	module.xfer(load);
	CHECK(load.atEnd());
	StateHasher after;
	module.crc(after);
	CHECK(after.value() == before.value());
}

size_t retailModuleCount(const RetailObjectWorld &world, const char *name)
{
	size_t count = 0;
	for (const ThingTemplate *thing : world.things().templates())
	{
		for (const ThingTemplate::Nugget &nugget : thing->getFinalOverride()->behaviorModules().nuggets())
		{
			count += nugget.name == name ? 1u : 0u;
		}
	}
	return count;
}
} // namespace

TEST_CASE("ring/body/eldest modules: exact INI fields parse and live behavior matches in both editions")
{
	for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		combattest::CombatWorld w;
		w.logic->setEdition(edition);
		ObjectCreationListStore ocls(w.w.keys);
		OclGuard guard(ocls);
		w.w.fx.env.blocks.registerBlock("ObjectCreationList", [](INI *ini) { ObjectCreationListStore::parseObjectCreationListDefinitionGlobal(ini); });
		std::string error = w.w.load(kRingBodyOcl, INI_LOAD_OVERWRITE, "ring-body-eldest.ocl.ini");
		REQUIRE_MESSAGE(error.empty(), error);
		error = w.w.load(kRingBodyObjects, INI_LOAD_OVERWRITE, "ring-body-eldest.objects.ini");
		REQUIRE_MESSAGE(error.empty(), error);
		CAPTURE(std::string(gameEditionName(edition)));

		const ThingTemplate *ringTemplate = w.w.get("RingBodyRingOwner");
		REQUIRE(ringTemplate != nullptr);
		const ThingTemplate::Nugget *ringNugget = ringTemplate->behaviorModules().find("ModuleTag_Ring");
		REQUIRE(ringNugget != nullptr);
		const auto *ringData = dynamic_cast<const OneRingPenaltyUpdateModuleData *>(ringNugget->data.get());
		REQUIRE(ringData != nullptr);
		CHECK(ringData->m_specialObjectName == "RingBodyMarker");
		CHECK(ringData->m_ringTimeBeforeSpawning == 0u);
		CHECK(ringData->m_timeSpentRoamingAround == 0u);
		CHECK(ringData->m_timeRingPowerSuppressed == 2u);
		CHECK(ringData->m_startingDistanceFromMe == 16.0f);
		CHECK(ringData->m_timeFrozenFromPenalty == 1u);
		CHECK(ringData->m_discoveredSound.empty());

		const auto *freeLifeData = dynamic_cast<const FreeLifeBodyModuleData *>(w.w.get("RingBodyFreeLife")->behaviorModules().find("BodyTag")->data.get());
		REQUIRE(freeLifeData != nullptr);
		CHECK(freeLifeData->m_freeLifeHealthPercent == 0.25f);
		CHECK(freeLifeData->m_freeLifeTime == 20u);
		CHECK(freeLifeData->m_freeLifeInvincible);
		CHECK(freeLifeData->m_freeLifeAnimCondition == ModelCondition::indexOf("USER_1"));
		CHECK(freeLifeData->m_freeLifeAnimFrames == 3u);
		CHECK(freeLifeData->m_freeLifeTriggerFrames == 1u);
		CHECK(freeLifeData->m_freeLifePrerequisiteUpgrade == "Upgrade_X");

		const ThingTemplate::Nugget *rainNugget = w.w.get("RingBodyRain")->behaviorModules().find("ModuleTag_Rain");
		REQUIRE(rainNugget != nullptr);
		const auto *rainData = dynamic_cast<const RainOfFireUpdateModuleData *>(rainNugget->data.get());
		REQUIRE(rainData != nullptr);
		CHECK(rainData->m_startRainTime == 0u);
		CHECK(rainData->m_darknessFadeTime == 2u);
		CHECK(rainData->m_rainEmitterHeight == 120.0f);
		CHECK(rainData->m_darknessLevel == 0.25f);
		CHECK(rainData->m_jitterRadius == 4.0f);
		CHECK(rainData->m_dpsMin == 10.0f);
		CHECK(rainData->m_dpsMax == 10.0f);
		CHECK(rainData->m_dpsRampupTime == 2.0f);
		CHECK(rainData->m_rainOffset.x == 0.0f);
		CHECK(rainData->m_rainOffset.y == 2.0f);

		const ThingTemplate::Nugget *broadcastNugget = w.w.get("RingBodyBroadcast")->behaviorModules().find("ModuleTag_Broadcast");
		REQUIRE(broadcastNugget != nullptr);
		const auto *broadcastData = dynamic_cast<const BroadcastStealthUpdateModuleData *>(broadcastNugget->data.get());
		REQUIRE(broadcastData != nullptr);
		CHECK(BitFlagsTest(broadcastData->m_allowKindOf, (size_t)ObjectTemplateInfoBuilder::kindOfIndex("INFANTRY")));
		CHECK(broadcastData->m_radius == 100.0f);
		CHECK(broadcastData->m_delayBetweenUpdates == 0);
		CHECK(broadcastData->m_persistantConditions == StealthUpdateModuleData::MOVING);

		const ThingTemplate::Nugget *spawnedNugget = w.w.get("RingBodyCreated")->behaviorModules().find("ModuleTag_Spawner");
		REQUIRE(spawnedNugget != nullptr);
		const auto *spawnedData = dynamic_cast<const SpawnedModelConditionCreateModuleData *>(spawnedNugget->data.get());
		REQUIRE(spawnedData != nullptr);
		REQUIRE(spawnedData->m_spawnerTriggers.size() == 1u);
		CHECK(spawnedData->m_spawnerTriggers[0].unit == "RingBodySpawner");
		CHECK(spawnedData->m_spawnerTriggers[0].newModelCondition[ModelCondition::indexOf("USER_1") >> 5] == (1u << (ModelCondition::indexOf("USER_1") & 31)));
		CHECK(spawnedData->m_spawnerTriggers[0].spawnerModelCondition[ModelCondition::indexOf("USER_2") >> 5] == (1u << (ModelCondition::indexOf("USER_2") & 31)));

		const auto *oathData = dynamic_cast<const ActiveBodyModuleData *>(w.w.get("RingBodyOathTarget")->behaviorModules().find("BodyTag")->data.get());
		REQUIRE(oathData != nullptr);
		CHECK(oathData->m_maxHealth == 100.0f);
		const auto *dieData = dynamic_cast<const CreateObjectDieIfEldestKindofModuleData *>(w.w.get("RingBodyEldest")->behaviorModules().find("ModuleTag_Die")->data.get());
		REQUIRE(dieData != nullptr);
		CHECK(dieData->m_creationList == "OCL_RingBodyOnDie");
		CHECK(dieData->m_objectFilter.rule == ObjectFilter::RULE_ANY);
		CHECK(BitFlagsTest(dieData->m_objectFilter.includeKindOf, (size_t)ObjectTemplateInfoBuilder::kindOfIndex("INFANTRY")));
		const auto *statusData = dynamic_cast<const StatusBitsUpgradeIfEldestKindofModuleData *>(w.w.get("RingBodyEldest")->behaviorModules().find("ModuleTag_Status")->data.get());
		REQUIRE(statusData != nullptr);
		CHECK(BitFlagsTest(statusData->m_statusToSet, (size_t)ObjectTemplateInfoBuilder::objectStatusIndex("UNSELECTABLE")));
		CHECK(statusData->m_objectFilter.rule == ObjectFilter::RULE_ANY);
		CHECK(BitFlagsTest(statusData->m_objectFilter.includeKindOf, (size_t)ObjectTemplateInfoBuilder::kindOfIndex("INFANTRY")));

		// Move the logic to a nonzero frame before the ring-bearing object is made; retail uses frame zero as the inactive sentinel.
		w.logic->runLogicFrame();
		Object *ringOwner = w.make("RingBodyRingOwner", w.teamA());
		REQUIRE(ringOwner != nullptr);
		auto *ring = dynamic_cast<OneRingPenaltyUpdate *>(ringOwner->findModule("OneRingPenaltyUpdate"));
		auto *ringStealth = StealthUpdate::of(*ringOwner);
		REQUIRE(ring != nullptr);
		REQUIRE(ringStealth != nullptr);
		ringStealth->toggleRing();
		ringOwner->setStatus((unsigned)CombatNames::status("STEALTHED"), true);
		for (int i = 0; i < 20; ++i)
		{
			w.logic->runLogicFrame();
		}
		CHECK(ring->specialObject() == INVALID_ID);
		CHECK(ring->penaltyStartFrame() == w.logic->getFrame());
		CHECK_FALSE(ringOwner->testStatus((unsigned)CombatNames::status("CAN_STEALTH")));

		Object *oathTarget = w.make("RingBodyOathTarget", w.teamA());
		Object *hero = w.make("RingBodyHero", w.teamB());
		Object *worker = w.make("RingBodyWorker", w.teamB());
		REQUIRE(oathTarget != nullptr);
		REQUIRE(hero != nullptr);
		REQUIRE(worker != nullptr);
		DamageInfo denied;
		denied.m_input.m_sourceID = worker->getID();
		denied.m_input.m_amount = 10.0f;
		denied.m_input.m_damageType = DAMAGE_HERO;
		oathTarget->getBodyModule()->attemptDamage(denied);
		CHECK(oathTarget->getBodyModule()->getHealth() == 100.0f);
		DamageInfo accepted = denied;
		accepted.m_input.m_sourceID = hero->getID();
		oathTarget->getBodyModule()->attemptDamage(accepted);
		CHECK(oathTarget->getBodyModule()->getHealth() == 90.0f);

		Object *freeLifeOwner = w.make("RingBodyFreeLife", w.teamA());
		REQUIRE(freeLifeOwner != nullptr);
		freeLifeOwner->giveUpgrade("Upgrade_X");
		auto *freeLife = dynamic_cast<FreeLifeBody *>(freeLifeOwner->getBodyModule());
		REQUIRE(freeLife != nullptr);
		freeLife->internalChangeHealth(-100.0f);
		CHECK(freeLife->getHealth() == 25.0f);
		CHECK(freeLife->hasUsedFreeLife());
		CHECK(freeLife->lastFreeLifeFrame() == w.logic->getFrame());

		Object *rainOwner = w.make("RingBodyRain", w.teamA());
		REQUIRE(rainOwner != nullptr);
		auto *rain = dynamic_cast<RainOfFireUpdate *>(rainOwner->findModule("RainOfFireUpdate"));
		REQUIRE(rain != nullptr);
		w.logic->random().enableCallLog(true);
		const size_t callsBeforeJitter = w.logic->random().callLog().size();
		rain->setScale(2.0f);
		rain->update();
		const auto &logAfterJitter = w.logic->random().callLog();
		REQUIRE(logAfterJitter.size() == callsBeforeJitter + 5u);
		CHECK(logAfterJitter[callsBeforeJitter + 0u].line == 125);
		CHECK(logAfterJitter[callsBeforeJitter + 1u].line == 142);
		CHECK(logAfterJitter[callsBeforeJitter + 2u].line == 143);
		CHECK(logAfterJitter[callsBeforeJitter + 3u].line == 142);
		CHECK(logAfterJitter[callsBeforeJitter + 4u].line == 143);
		CHECK(rain->intensity() == 2.0f);
		CHECK(rain->darkness() == 0.0f);
		CHECK(rain->lightScale() == 1.0f);
		CHECK(rain->rampup() == 0.5f);
		CHECK(rain->pendingDrops() == 0.0f); // exactly two pending drops are consumed without camera-centered impacts
		CHECK(rain->stopLines().size() == 1u);

		// RW 0x008AFA5B..0x008AFAD3 / BFME2 RVA 0x004AC3F1..0x004AC469: JitterRadius <= 0 skips both jitter draws (142 & 143).
		Object *rainNoJitterOwner = w.make("RingBodyRainNoJitter", w.teamA());
		REQUIRE(rainNoJitterOwner != nullptr);
		auto *rainNoJitter = dynamic_cast<RainOfFireUpdate *>(rainNoJitterOwner->findModule("RainOfFireUpdate"));
		REQUIRE(rainNoJitter != nullptr);
		const size_t callsBeforeNoJitter = w.logic->random().callLog().size();
		rainNoJitter->setScale(2.0f);
		rainNoJitter->update();
		const auto &logAfterNoJitter = w.logic->random().callLog();
		REQUIRE(logAfterNoJitter.size() == callsBeforeNoJitter + 1u);
		CHECK(logAfterNoJitter[callsBeforeNoJitter].line == 125);
		CHECK(rainNoJitter->pendingDrops() == 0.0f);
		w.logic->random().enableCallLog(false);

		Object *broadcaster = w.make("RingBodyBroadcast", w.teamA());
		Object *stealthTarget = w.make("RingBodyStealthTarget", w.teamA());
		REQUIRE(broadcaster != nullptr);
		REQUIRE(stealthTarget != nullptr);
		Coord3D center{ 100.0f, 100.0f, 0.0f };
		broadcaster->setPosition(&center);
		stealthTarget->setPosition(&center);
		auto *broadcast = dynamic_cast<BroadcastStealthUpdate *>(broadcaster->findModule("BroadcastStealthUpdate"));
		auto *targetStealth = StealthUpdate::of(*stealthTarget);
		REQUIRE(broadcast != nullptr);
		REQUIRE(targetStealth != nullptr);
		broadcast->update();
		CHECK(broadcast->stealthedObjects().size() == 1u);
		CHECK(targetStealth->forbiddenConditions() == StealthUpdateModuleData::MOVING);
		broadcast->onDelete();
		CHECK(targetStealth->forbiddenConditions() == (StealthUpdateModuleData::ATTACKING | StealthUpdateModuleData::MOVING));

		Object *spawner = w.make("RingBodySpawner", w.teamA());
		REQUIRE(spawner != nullptr);
		spawner->setModelConditionState(ModelCondition::indexOf("USER_2"), true);
		const ObjectCreationList *spawnedList = ocls.findObjectCreationList("OCL_RingBodySpawned");
		REQUIRE(spawnedList != nullptr);
		const std::vector<Object *> spawnedObjects = spawnedList->create(*w.logic, spawner, Coord3D{ 100.0f, 100.0f, 0.0f });
		REQUIRE(spawnedObjects.size() == 1u);
		Object *created = spawnedObjects[0];
		auto *spawnerModule = dynamic_cast<SpawnedModelConditionCreate *>(created->findModule("SpawnedModelConditionCreate"));
		REQUIRE(spawnerModule != nullptr);
		CHECK(created->testModelCondition(ModelCondition::indexOf("USER_1")));
		CHECK(created->testModelCondition(ModelCondition::indexOf("USER_3")));

		Object *eldest = w.make("RingBodyEldest", w.teamA());
		w.logic->runLogicFrame();
		Object *younger = w.make("RingBodyEldest", w.teamA());
		REQUIRE(eldest != nullptr);
		REQUIRE(younger != nullptr);
		auto *eldestDie = dynamic_cast<CreateObjectDieIfEldestKindof *>(eldest->findModule("CreateObjectDieIfEldestKindof"));
		auto *youngerDie = dynamic_cast<CreateObjectDieIfEldestKindof *>(younger->findModule("CreateObjectDieIfEldestKindof"));
		auto *eldestStatus = dynamic_cast<StatusBitsUpgradeIfEldestKindof *>(eldest->findModule("StatusBitsUpgradeIfEldestKindof"));
		auto *youngerStatus = dynamic_cast<StatusBitsUpgradeIfEldestKindof *>(younger->findModule("StatusBitsUpgradeIfEldestKindof"));
		REQUIRE(eldestDie != nullptr);
		REQUIRE(youngerDie != nullptr);
		REQUIRE(eldestStatus != nullptr);
		REQUIRE(youngerStatus != nullptr);
		DieModuleInterface::Event death;
		eldestDie->onDie(death);
		youngerDie->onDie(death);
		CHECK(eldestDie->createdCount() == 1u);
		CHECK(youngerDie->createdCount() == 0u);
		eldest->giveUpgrade("Upgrade_X");
		younger->giveUpgrade("Upgrade_X");
		CHECK(eldest->testStatus((unsigned)ObjectTemplateInfoBuilder::objectStatusIndex("UNSELECTABLE")));
		CHECK_FALSE(younger->testStatus((unsigned)ObjectTemplateInfoBuilder::objectStatusIndex("UNSELECTABLE")));

		Object *tiedFirst = w.make("RingBodyEldest", w.teamB());
		Object *tiedSecond = w.make("RingBodyEldest", w.teamB());
		REQUIRE(tiedFirst != nullptr);
		REQUIRE(tiedSecond != nullptr);
		auto *tiedFirstDie = dynamic_cast<CreateObjectDieIfEldestKindof *>(tiedFirst->findModule("CreateObjectDieIfEldestKindof"));
		auto *tiedSecondDie = dynamic_cast<CreateObjectDieIfEldestKindof *>(tiedSecond->findModule("CreateObjectDieIfEldestKindof"));
		REQUIRE(tiedFirstDie != nullptr);
		REQUIRE(tiedSecondDie != nullptr);
		CHECK(tiedFirstDie->creationFrame() == tiedSecondDie->creationFrame());
		tiedFirstDie->onDie(death);
		tiedSecondDie->onDie(death);
		CHECK(tiedFirstDie->createdCount() == 1u);
		CHECK(tiedSecondDie->createdCount() == 0u);
		tiedFirst->giveUpgrade("Upgrade_X");
		tiedSecond->giveUpgrade("Upgrade_X");
		CHECK(tiedFirst->testStatus((unsigned)ObjectTemplateInfoBuilder::objectStatusIndex("UNSELECTABLE")));
		CHECK_FALSE(tiedSecond->testStatus((unsigned)ObjectTemplateInfoBuilder::objectStatusIndex("UNSELECTABLE")));

		for (const char *moduleName : { "OneRingPenaltyUpdate", "OathbreakerBody", "FreeLifeBody", "RainOfFireUpdate", "BroadcastStealthUpdate", "SpawnedModelConditionCreate", "CreateObjectDieIfEldestKindof", "StatusBitsUpgradeIfEldestKindof" })
		{
			Object *owner = moduleName == std::string("OathbreakerBody") ? oathTarget : moduleName == std::string("FreeLifeBody") ? freeLifeOwner :
				moduleName == std::string("RainOfFireUpdate") ? rainOwner : moduleName == std::string("BroadcastStealthUpdate") ? broadcaster :
				moduleName == std::string("SpawnedModelConditionCreate") ? created : moduleName == std::string("CreateObjectDieIfEldestKindof") ? eldest :
				moduleName == std::string("StatusBitsUpgradeIfEldestKindof") ? eldest : ringOwner;
			Module *module = owner->findModule(moduleName);
			REQUIRE_MESSAGE(module != nullptr, moduleName);
			roundTrip(*module);
		}
	}
}

TEST_CASE("ring/body/eldest modules: retail template parsers load both editions")
{
	struct RetailEdition
	{
		const char *name;
		retailtest::Mount *mount;
	};
	const std::array<RetailEdition, 2> editions = { RetailEdition{ "RotWK 2.01", retailtest::pureMount() }, RetailEdition{ "BFME2 1.06", retailtest::bfme2Mount() } };
	for (const RetailEdition &edition : editions)
	{
		if (!edition.mount || !edition.mount->fs)
		{
			retailtest::printSkip(edition.name);
			continue;
		}
		RetailObjectWorld world(*edition.mount->fs);
		std::string error;
		REQUIRE_MESSAGE(world.load(&error), error);
		CAPTURE(edition.name);
		const std::array<const char *, 8> moduleNames = { "OneRingPenaltyUpdate", "OathbreakerBody", "FreeLifeBody", "RainOfFireUpdate", "BroadcastStealthUpdate", "SpawnedModelConditionCreate", "CreateObjectDieIfEldestKindof", "StatusBitsUpgradeIfEldestKindof" };
		// Both retail template catalogs load successfully and contain no active instances of these eight behavior names.
		const std::array<std::array<size_t, 8>, 2> expectedCounts = { std::array<size_t, 8>{ 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u },
			std::array<size_t, 8>{ 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u } };
		const size_t editionIndex = std::string(edition.name) == "RotWK 2.01" ? 0u : 1u;
		for (size_t i = 0; i < moduleNames.size(); ++i)
		{
			const size_t actual = retailModuleCount(world, moduleNames[i]);
			CHECK_MESSAGE(actual == expectedCounts[editionIndex][i], moduleNames[i] << " retail template count = " << actual);
		}
	}
}

TEST_CASE("ring/body/eldest modules: BFME1 fixture fields remain accepted for its four listed modules")
{
	objtest::World w(true);
	LogicModules::registerAll(w.modules);
	w.fx.mount({ { "Data\\INI\\Default\\SubsystemLegend.ini", "; BFME1 field fixture\r\n" } });
	const std::string ini =
		"Object Bfme1RingBodyFieldCheck\n"
		"  KindOf = INFANTRY\n"
		"  Body = FreeLifeBody ModuleTag_FreeLife\n"
		"    MaxHealth = 100\n"
		"    FreeLifeHealthPercent = 25%\n"
		"    FreeLifeTime = 4000\n"
		"    FreeLifeInvincible = Yes\n"
		"    FreeLifeAnimAndDuration = AnimState:USER_1 AnimTime:600 TriggerTime:200\n"
		"    FreeLifePrerequisiteUpgrade = Upgrade_X\n"
		"  End\n"
		"  Behavior = OneRingPenaltyUpdate ModuleTag_Ring\n"
		"    SpecialObjectName = Marker\n"
		"    RingTimeBeforeSpawning = 200\n"
		"    TimeSpentRoamingAround = 400\n"
		"    TimeRingPowerSuppressed = 600\n"
		"    StartingDistanceFromMe = 16.0\n"
		"    TimeFrozenFromPenalty = 800\n"
		"    DiscoveredSound = NoSound\n"
		"  End\n"
		"  Behavior = RainOfFireUpdate ModuleTag_Rain\n"
		"    StartRainTime = 200\n"
		"    DarknessFadeTime = 400\n"
		"    RainEmitterHeight = 120.0\n"
		"    DarknessLevel = 0.25\n"
		"    JitterRadius = 4.0\n"
		"    DPSMin = 1.0\n"
		"    DPSMax = 2.0\n"
		"    DPSRampupTime = 600\n"
		"    RainOffset = X:0.0 Y:2.0\n"
		"  End\n"
		"  Behavior = BroadcastStealthUpdate ModuleTag_Broadcast\n"
		"    AllowKindOf = INFANTRY\n"
		"    Radius = 100.0\n"
		"    DelayBetweenUpdates = 200\n"
		"  End\n"
		"End\n";
	const std::string error = w.load(ini, INI_LOAD_OVERWRITE, "bfme1-ring-body-fields.ini");
	REQUIRE_MESSAGE(error.empty(), error);
	const ThingTemplate *thing = w.get("Bfme1RingBodyFieldCheck");
	REQUIRE(thing != nullptr);
	const auto *freeLife = dynamic_cast<const FreeLifeBodyModuleData *>(thing->behaviorModules().find("ModuleTag_FreeLife")->data.get());
	REQUIRE(freeLife != nullptr);
	CHECK(freeLife->m_freeLifeHealthPercent == 0.25f);
	CHECK(freeLife->m_freeLifeTime == 20u);
	CHECK(freeLife->m_freeLifeInvincible);
	CHECK(freeLife->m_freeLifeAnimCondition == ModelCondition::indexOf("USER_1"));
	CHECK(freeLife->m_freeLifeAnimFrames == 3u);
	CHECK(freeLife->m_freeLifeTriggerFrames == 1u);
	CHECK(freeLife->m_freeLifePrerequisiteUpgrade == "Upgrade_X");
	const auto *ring = dynamic_cast<const OneRingPenaltyUpdateModuleData *>(thing->behaviorModules().find("ModuleTag_Ring")->data.get());
	REQUIRE(ring != nullptr);
	CHECK(ring->m_specialObjectName == "Marker");
	CHECK(ring->m_ringTimeBeforeSpawning == 1u);
	CHECK(ring->m_timeSpentRoamingAround == 2u);
	CHECK(ring->m_timeRingPowerSuppressed == 3u);
	CHECK(ring->m_startingDistanceFromMe == 16.0f);
	CHECK(ring->m_timeFrozenFromPenalty == 4u);
	CHECK(ring->m_discoveredSound.empty());
	const auto *rain = dynamic_cast<const RainOfFireUpdateModuleData *>(thing->behaviorModules().find("ModuleTag_Rain")->data.get());
	REQUIRE(rain != nullptr);
	CHECK(rain->m_startRainTime == 1u);
	CHECK(rain->m_darknessFadeTime == 2u);
	CHECK(rain->m_rainEmitterHeight == 120.0f);
	CHECK(rain->m_darknessLevel == 0.25f);
	CHECK(rain->m_jitterRadius == 4.0f);
	CHECK(rain->m_dpsMin == 1.0f);
	CHECK(rain->m_dpsMax == 2.0f);
	CHECK(rain->m_dpsRampupTime == 3.0f);
	CHECK(rain->m_rainOffset.x == 0.0f);
	CHECK(rain->m_rainOffset.y == 2.0f);
	const auto *broadcast = dynamic_cast<const BroadcastStealthUpdateModuleData *>(thing->behaviorModules().find("ModuleTag_Broadcast")->data.get());
	REQUIRE(broadcast != nullptr);
	CHECK(BitFlagsTest(broadcast->m_allowKindOf, (size_t)ObjectTemplateInfoBuilder::kindOfIndex("INFANTRY")));
	CHECK(broadcast->m_radius == 100.0f);
	CHECK(broadcast->m_delayBetweenUpdates == 200);
}

TEST_CASE("RainOfFireUpdate reports S-7782 and keeps camera-independent weather state")
{
	combattest::CombatWorld w;
	const std::vector<std::string> stops = w.logic->report().stops;
	const auto count = std::count_if(stops.begin(), stops.end(), [](const std::string &line) { return line.find("[S-7782]") == 0; });
	CHECK(count == 1);
	CHECK(RainOfFireUpdate::stopLines().size() == 1u);
}

TEST_CASE("ring/body/eldest review regressions: BroadcastStealth TriggeredBy, OathbreakerBody snapshot xfer, FreeLifeInvincible, and SpawnedModelCondition early return")
{
	const std::string extraIni =
		"Object RingBodyBroadcastUpgraded\n"
		"  KindOf = STRUCTURE\n"
		"  Body = ActiveBody BodyTag\n"
		"    MaxHealth = 100\n"
		"  End\n"
		"  Behavior = BroadcastStealthUpdate ModuleTag_Broadcast\n"
		"    TriggeredBy = Upgrade_X\n"
		"    AllowKindOf = INFANTRY\n"
		"    Radius = 100.0\n"
		"    DelayBetweenUpdates = 0\n"
		"    PersistantConditions = MOVING\n"
		"  End\n"
		"End\n"
		"Object RingBodyCreatedTwoTriggers\n"
		"  KindOf = INFANTRY SELECTABLE\n"
		"  Body = ActiveBody BodyTag\n"
		"    MaxHealth = 100\n"
		"  End\n"
		"  Behavior = SpawnedModelConditionCreate ModuleTag_Spawner\n"
		"    SpawnerTrigger = UNIT:RingBodySpawner:NEWMODELCONDITION:USER_1:SPAWNERMODELCONDITION:USER_2\n"
		"    SpawnerTrigger = UNIT:RingBodySpawner:NEWMODELCONDITION:USER_4\n"
		"  End\n"
		"End\n"
		"Object RingBodyMissingSpecial\n"
		"  KindOf = INFANTRY SELECTABLE\n"
		"  Body = ActiveBody BodyTag\n"
		"    MaxHealth = 100\n"
		"  End\n"
		"  Behavior = StealthUpdate ModuleTag_Stealth\n"
		"    InnateStealth = Yes\n"
		"    StartsActive = Yes\n"
		"    RingAnimTimeOn = 200\n"
		"  End\n"
		"  Behavior = OneRingPenaltyUpdate ModuleTag_Ring\n"
		"    SpecialObjectName = NoSuchSpecialTemplate\n"
		"    RingTimeBeforeSpawning = 0\n"
		"    TimeSpentRoamingAround = 200\n"
		"    TimeRingPowerSuppressed = 400\n"
		"  End\n"
		"End\n"
		"Object RingBodyFreeLifeNumericPercent\n"
		"  KindOf = INFANTRY\n"
		"  Body = FreeLifeBody BodyTag\n"
		"    MaxHealth = 100\n"
		"    FreeLifeHealthPercent = 25\n"
		"  End\n"
		"End\n";

	for (GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		combattest::CombatWorld w;
		w.logic->setEdition(edition);
		ObjectCreationListStore ocls(w.w.keys);
		OclGuard guard(ocls);
		w.w.fx.env.blocks.registerBlock("ObjectCreationList", [](INI *ini) { ObjectCreationListStore::parseObjectCreationListDefinitionGlobal(ini); });
		REQUIRE_MESSAGE(w.w.load(kRingBodyOcl, INI_LOAD_OVERWRITE, "ring-body-reg.ocl.ini").empty(), "ocl");
		REQUIRE_MESSAGE(w.w.load(std::string(kRingBodyObjects) + extraIni, INI_LOAD_OVERWRITE, "ring-body-reg.objects.ini").empty(), "objects");
		CAPTURE(std::string(gameEditionName(edition)));

		// 1. BroadcastStealthUpdate honors getUpgrade() and TriggeredBy gating (RW 0x008A6AF8 / BFME2 RVA 0x004A347F)
		Object *broadcaster = w.make("RingBodyBroadcastUpgraded", w.teamA());
		Object *target = w.make("RingBodyStealthTarget", w.teamA());
		REQUIRE(broadcaster != nullptr);
		REQUIRE(target != nullptr);
		const Coord3D center{ 100.0f, 100.0f, 0.0f };
		broadcaster->setPosition(&center);
		target->setPosition(&center);
		auto *broadcast = dynamic_cast<BroadcastStealthUpdate *>(broadcaster->findModule("BroadcastStealthUpdate"));
		auto *stealth = StealthUpdate::of(*target);
		REQUIRE(broadcast != nullptr);
		REQUIRE(broadcast->getUpgrade() == broadcast);
		REQUIRE(stealth != nullptr);
		w.logic->runLogicFrame();
		CHECK_FALSE(broadcast->isAlreadyUpgraded());
		CHECK(broadcast->stealthedObjects().empty());
		CHECK(stealth->forbiddenConditions() == (StealthUpdateModuleData::ATTACKING | StealthUpdateModuleData::MOVING));
		broadcaster->giveUpgrade("Upgrade_X");
		w.logic->runLogicFrame();
		CHECK(broadcast->isAlreadyUpgraded());
		CHECK(broadcast->stealthedObjects().size() == 1u);
		CHECK(stealth->forbiddenConditions() == StealthUpdateModuleData::MOVING);
		broadcaster->removeUpgrade(Player::resolveUpgrade("Upgrade_X", false));
		CHECK_FALSE(broadcast->isAlreadyUpgraded());
		CHECK(broadcast->stealthedObjects().empty());
		CHECK(stealth->forbiddenConditions() == (StealthUpdateModuleData::ATTACKING | StealthUpdateModuleData::MOVING));
		w.logic->runLogicFrame();
		CHECK(broadcast->stealthedObjects().empty());
		CHECK(stealth->forbiddenConditions() == (StealthUpdateModuleData::ATTACKING | StealthUpdateModuleData::MOVING));

		// 2. OathbreakerBody implements OBFME_MODULE_XFER and round-trips through obfme:Objects snapshot
		Object *oath = w.make("RingBodyOathTarget", w.teamA());
		REQUIRE(oath != nullptr);
		REQUIRE(oath->findModule("OathbreakerBody") != nullptr);
		CHECK(oath->findModule("OathbreakerBody")->xferClass() == typeid(OathbreakerBody));
		const ObjectID oathId = oath->getID();
		std::vector<std::uint8_t> snapshot;
		w.logic->gameState().saveBlocks({ "obfme:Objects" }, snapshot);
		REQUIRE(!snapshot.empty());
		w.logic->gameState().loadBlocks({ "obfme:Objects" }, snapshot);
		Object *oathLoaded = w.logic->findObjectByID(oathId);
		REQUIRE(oathLoaded != nullptr);
		CHECK(oathLoaded->getBodyModule()->getHealth() == 100.0f);

		// 3. FreeLifeBody FreeLifeInvincible ignores damage while the free-life anim condition is active (RW 0x008C5AE6 / BFME2 RVA 0x004C193C)
		Object *freeOwner = w.make("RingBodyFreeLife", w.teamA());
		REQUIRE(freeOwner != nullptr);
		freeOwner->giveUpgrade("Upgrade_X");
		DamageInfo lethal;
		lethal.m_input.m_amount = 100.0f;
		lethal.m_input.m_damageType = DAMAGE_HERO;
		freeOwner->getBodyModule()->attemptDamage(lethal);
		CHECK(freeOwner->getBodyModule()->getHealth() == 25.0f);
		CHECK(freeOwner->testModelCondition(ModelCondition::indexOf("USER_1")));
		DamageInfo chip;
		chip.m_input.m_amount = 10.0f;
		chip.m_input.m_damageType = DAMAGE_HERO;
		freeOwner->getBodyModule()->attemptDamage(chip);
		CHECK(freeOwner->getBodyModule()->getHealth() == 25.0f); // ignored while USER_1 is active
		for (int i = 0; i < 4; ++i)
		{
			w.logic->runLogicFrame();
		}
		CHECK_FALSE(freeOwner->testModelCondition(ModelCondition::indexOf("USER_1")));
		freeOwner->getBodyModule()->attemptDamage(chip);
		CHECK(freeOwner->getBodyModule()->getHealth() == 15.0f); // applies once anim condition expires

		// 4. SpawnedModelConditionCreate matches retail early return on first UNIT match whose SPAWNERMODELCONDITION is unmet (RW 0x007A79FB / BFME2 RVA 0x003A466D)
		Object *spawner = w.make("RingBodySpawner", w.teamA());
		Object *twoTrig = w.make("RingBodyCreatedTwoTriggers", w.teamA());
		REQUIRE(spawner != nullptr);
		REQUIRE(twoTrig != nullptr);
		auto *smc = dynamic_cast<SpawnedModelConditionCreate *>(twoTrig->findModule("SpawnedModelConditionCreate"));
		REQUIRE(smc != nullptr);
		smc->applySpawnerTrigger(spawner);
		CHECK_FALSE(twoTrig->testModelCondition(ModelCondition::indexOf("USER_1")));
		CHECK_FALSE(twoTrig->testModelCondition(ModelCondition::indexOf("USER_4")));

		// 5. Pre-port v1 UnportedUpdateModule / UnportedBehaviorModule shell saves load cleanly into all 8 ported modules
		UnportedBehaviorModule behaviorShellMod(nullptr, nullptr, 0);
		XferSave behaviorSave;
		behaviorShellMod.xfer(behaviorSave);
		const std::vector<std::uint8_t> behaviorShell = behaviorSave.data();

		UnportedUpdateModule updateShellMod(nullptr, nullptr, MODULEINTERFACE_UPDATE);
		XferSave updateSave;
		updateShellMod.xfer(updateSave);
		const std::vector<std::uint8_t> updateShell = updateSave.data();

		{
			Object *ringOwner = w.make("RingBodyRingOwner", w.teamA());
			auto *ring = dynamic_cast<OneRingPenaltyUpdate *>(ringOwner->findModule("OneRingPenaltyUpdate"));
			REQUIRE(ring != nullptr);
			XferLoad l(updateShell);
			ring->xfer(l);
			CHECK(l.atEnd());
			CHECK(ring->specialObject() == INVALID_ID);
			CHECK(ring->ringActiveFrame() == 0u);
			CHECK(ring->penaltyStartFrame() == 0u);
		}
		{
			Object *oathShell = w.make("RingBodyOathTarget", w.teamA());
			auto *oathMod = dynamic_cast<OathbreakerBody *>(oathShell->findModule("OathbreakerBody"));
			REQUIRE(oathMod != nullptr);
			XferLoad l(behaviorShell);
			oathMod->xfer(l);
			CHECK(l.atEnd());
			CHECK(oathMod->getHealth() == 100.0f);
		}
		{
			Object *freeShell = w.make("RingBodyFreeLife", w.teamA());
			auto *freeMod = dynamic_cast<FreeLifeBody *>(freeShell->findModule("FreeLifeBody"));
			REQUIRE(freeMod != nullptr);
			XferLoad l(behaviorShell);
			freeMod->xfer(l);
			CHECK(l.atEnd());
			CHECK_FALSE(freeMod->hasUsedFreeLife());
			CHECK(freeMod->lastFreeLifeFrame() == 0xFFFFFFFFu);
			CHECK(freeMod->getHealth() == 100.0f);
		}
		{
			Object *rainShell = w.make("RingBodyRain", w.teamA());
			auto *rainMod = dynamic_cast<RainOfFireUpdate *>(rainShell->findModule("RainOfFireUpdate"));
			REQUIRE(rainMod != nullptr);
			rainMod->setScale(3.0f);
			XferLoad l(updateShell);
			rainMod->xfer(l);
			CHECK(l.atEnd());
			CHECK(rainMod->intensity() == 1.0f);
			CHECK(rainMod->darkness() == 0.0f);
			CHECK(rainMod->pendingDrops() == 0.0f);
		}
		{
			Object *broadcastShell = w.make("RingBodyBroadcastUpgraded", w.teamA());
			auto *broadcastMod = dynamic_cast<BroadcastStealthUpdate *>(broadcastShell->findModule("BroadcastStealthUpdate"));
			REQUIRE(broadcastMod != nullptr);
			XferLoad l(updateShell);
			broadcastMod->xfer(l);
			CHECK(l.atEnd());
			CHECK_FALSE(broadcastMod->isAlreadyUpgraded());
			CHECK(broadcastMod->stealthedObjects().empty());
		}
		{
			Object *smcShell = w.make("RingBodyCreatedTwoTriggers", w.teamA());
			auto *smcMod = dynamic_cast<SpawnedModelConditionCreate *>(smcShell->findModule("SpawnedModelConditionCreate"));
			REQUIRE(smcMod != nullptr);
			XferLoad l(behaviorShell);
			smcMod->xfer(l);
			CHECK(l.atEnd());
		}
		{
			// 6. FreeLifeHealthPercent parses percent-form numbers (25 -> 0.25) via INI::parsePercentToReal (RW 0xC727F8 / BFME2 0x004C184B)
			const auto *numPct = dynamic_cast<const FreeLifeBodyModuleData *>(
				w.w.get("RingBodyFreeLifeNumericPercent")->behaviorModules().find("BodyTag")->data.get());
			REQUIRE(numPct != nullptr);
			CHECK(numPct->m_freeLifeHealthPercent == 0.25f);

			// 7. Missing SpecialObjectName reports a named error instead of silently returning
			Object *badRing = w.make("RingBodyMissingSpecial", w.teamA());
			REQUIRE(badRing != nullptr);
			StealthUpdate *badStealth = StealthUpdate::of(*badRing);
			REQUIRE(badStealth != nullptr);
			badStealth->toggleRing();
			badRing->setStatus((unsigned)CombatNames::status("STEALTHED"), true);
			for (int i = 0; i < 20; ++i)
			{
				w.logic->runLogicFrame();
			}
			const auto &errs = w.logic->report().errors;
			CHECK(std::any_of(errs.begin(), errs.end(),
				[](const std::string &e) { return e.find("SpecialObjectName 'NoSuchSpecialTemplate' is not a template") != std::string::npos; }));
		}
		{
			Object *eldestShell = w.make("RingBodyEldest", w.teamA());
			auto *dieMod = dynamic_cast<CreateObjectDieIfEldestKindof *>(eldestShell->findModule("CreateObjectDieIfEldestKindof"));
			auto *statusMod = dynamic_cast<StatusBitsUpgradeIfEldestKindof *>(eldestShell->findModule("StatusBitsUpgradeIfEldestKindof"));
			REQUIRE(dieMod != nullptr);
			REQUIRE(statusMod != nullptr);
			{
				XferLoad l(behaviorShell);
				dieMod->xfer(l);
				CHECK(l.atEnd());
				CHECK(dieMod->createdCount() == 0u);
			}
			{
				XferLoad l(behaviorShell);
				statusMod->xfer(l);
				CHECK(l.atEnd());
				CHECK_FALSE(statusMod->isAlreadyUpgraded());
			}
		}
	}
}
