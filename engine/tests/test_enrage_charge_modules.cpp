// OpenBFME unit tests. The six combat/enrage/charge modules share BFME2 1.06 and RotWK 2.01 rules.

#include "doctest.h"

#include "BuildTestUtil.h"
#include "StartTestUtil.h"

#include "Common/Player.h"
#include "Common/SpecialPower.h"
#include "Common/StateHash.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Damage.h"
#include "GameLogic/BitFlags.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/EnrageChargeModules.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/Object/RetailObjectWorld.h"
#include "GameLogic/SimMath.h"
#include "ObjectTestUtil.h"

#include <array>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr std::array<const char *, 6> kModuleNames = { "EntEnragedUpdate", "EnragedBehavior", "RampageBehavior", "WargBehavior", "GloriousChargeUpdate",
	"WoundArrowUpdate" };

template <typename Module, typename Mutate>
void checkRoundTrip(Module &module, Mutate mutate)
{
	StateHasher before;
	module.crc(before);
	XferSave save;
	module.xfer(save);
	mutate();
	XferLoad load(save.data());
	module.xfer(load);
	StateHasher after;
	module.crc(after);
	CHECK(after.value() == before.value());
}

void checkRetailWorld(retailtest::Mount &mount, const char *edition)
{
	REQUIRE_MESSAGE(mount.fs, mount.error);
	RetailObjectWorld world(*mount.fs);
	auto context = world.enterContext();
	std::string error;
	REQUIRE_MESSAGE(world.load(&error), error);
	for (const char *name : kModuleNames)
	{
		INFO(edition << " template parse: " << name);
		const ModuleFactory::ModuleTemplate *module = world.modules().findModuleTemplate(name, MODULETYPE_BEHAVIOR);
		REQUIRE(module);
		CHECK(module->typed);
		CHECK(module->portedModule);
		size_t declared = 0;
		size_t found = 0;
		size_t typed = 0;
		const auto declaration = world.modules().declarationCounts().find(name);
		if (declaration != world.modules().declarationCounts().end()) declared = declaration->second;
		for (const ThingTemplate *tt : world.things().templates())
		{
			for (const ThingTemplate::Nugget &n : tt->getFinalOverride()->behaviorModules().nuggets())
			{
				if (n.name == name)
				{
					++found;
					if (!dynamic_cast<const RawModuleData *>(n.data.get())) ++typed;
				}
			}
		}
		CHECK(found == declared);
		CHECK(typed == found);
	}
}

const Player *playerAtStart(GameLogic &logic, int start)
{
	for (int i = 0; i < logic.players().getPlayerCount(); ++i)
	{
		const Player *player = logic.players().getNthPlayer(i);
		if (player && player->getPlayerTemplate() && player->getPlayerTemplate()->m_playableSide && player->getMultiplayerStartIndex() == start)
		{
			return player;
		}
	}
	return nullptr;
}

Coord3D besideFortress(GameLogic &logic, const Player *owner)
{
	for (Object *object = logic.getFirstObject(); object; object = object->getNextObject())
	{
		if (object->getControllingPlayer() == owner && object->isKindOfName("COMMANDCENTER") && !object->isEffectivelyDead())
		{
			return Coord3D{ object->getPosition()->x + 500.0f, object->getPosition()->y, object->getPosition()->z };
		}
	}
	return Coord3D{};
}

template <typename Module>
Module *moduleOf(Object &object, const char *name)
{
	return dynamic_cast<Module *>(object.findModule(name));
}

Object *spawnModuleObject(buildtest::Game &game, const ThingTemplate *tt, const Player *owner, const Coord3D &at, std::string &error)
{
	if (!tt || !owner)
	{
		return nullptr;
	}
	return game.live->createObject(tt->getName(), owner->getPlayerIndex(), at, 0.0f, &error);
}

template <typename Data>
void addTestModule(RetailObjectWorld &world, ThingTemplate &tt, const char *name, const char *tag, const std::shared_ptr<Data> &data)
{
	data->setModuleTagNameKey(world.nameKeys().nameToKey(tag));
	data->setModuleTagName(tag);
	tt.addModuleInfo(tt.moduleList(MODULETYPE_BEHAVIOR), name, tag, data,
		world.modules().findModuleInterfaceMask(name, MODULETYPE_BEHAVIOR), false, false);
}
} // namespace

TEST_CASE("enrage charge modules: both retail worlds bind all six typed modules and account for template declarations")
{
	retailtest::Mount *rotwk = retailtest::pureMount();
	retailtest::Mount *bfme2 = retailtest::bfme2Mount();
	if (!rotwk || !bfme2)
	{
		retailtest::printSkip("enrage charge retail templates (set ROTWK_INSTALL and BFME2_INSTALL)");
		return;
	}
	checkRetailWorld(*rotwk, "RotWK 2.01");
	checkRetailWorld(*bfme2, "BFME2 1.06");
}

TEST_CASE("enrage charge modules: all six FieldParse tables load exact values")
{
	objtest::World world;
	EntEnragedUpdate::registerClass(world.modules);
	EnragedBehavior::registerClass(world.modules);
	RampageBehavior::registerClass(world.modules);
	WargBehavior::registerClass(world.modules);
	GloriousChargeUpdate::registerClass(world.modules);
	WoundArrowUpdate::registerClass(world.modules);
	const std::string error = world.load(
		"Object EnrageChargeFieldParseProbe\n"
		" Behavior = EntEnragedUpdate ModuleTag_Ent\n"
		"  ScanDelayTime = 2200\n  EnragedTime = 24600\n  TimeUntilCanRageAgain = 91200\n  ScanDistance = 321.5\n"
		"  HatedObjectFilter = NONE\n  FriendlyDeadFilter = NONE\n"
		"  EnragedTransitionTime = 15600\n  EnragedTransitionFX = None\n  EnragedOnBuffFX = None\n  EnragedOffBuffFX = None\n"
		" End\n"
		" Behavior = EnragedBehavior ModuleTag_Enraged\n  EnragedLifeTimer = 91.5\n End\n"
		" Behavior = RampageBehavior ModuleTag_Rampage\n"
		"  RampageHealthThreshold = 0.42\n  RampageLifeTimer = 31\n  RampageAngryLifeTimer = 17\n"
		"  RampageResetTimer = 19\n  RampageEnemyCheckRange = 201.25\n  RampageEnemyThreshold = 2\n"
		"  RequiredUpgrade = Upgrade_TestRampage\n"
		" End\n"
		" Behavior = WargBehavior ModuleTag_Warg\n End\n"
		" Behavior = GloriousChargeUpdate ModuleTag_Charge\n"
		"  BonusRadius = 111.25\n  SpeechDuration = 13400\n  UpdateInterval = 2600\n"
		" End\n"
		" Behavior = WoundArrowUpdate ModuleTag_Wound\n  FleeDistance = 77.5\n  ForbiddenConditions = MOUNTED\n End\n"
		"End\n");
	REQUIRE_MESSAGE(error.empty(), error);
	const ThingTemplate *tt = world.get("EnrageChargeFieldParseProbe");
	REQUIRE(tt);
	std::array<bool, 6> sawModule = {};
	for (const ThingTemplate::Nugget &n : tt->behaviorModules().nuggets())
	{
		if (n.name == "EntEnragedUpdate")
		{
			sawModule[0] = true;
			const auto *d = dynamic_cast<const EntEnragedUpdateModuleData *>(n.data.get());
			REQUIRE(d);
			CHECK(d->m_scanDelayTime == 11);
			CHECK(d->m_enragedTime == 123);
			CHECK(d->m_timeUntilCanRageAgain == 456);
			CHECK(d->m_scanDistance == 321.5f);
			CHECK(d->m_hatedObjectFilter.rule == ObjectFilter::RULE_NONE);
			CHECK_FALSE(d->m_hatedObjectFilter.flag);
			CHECK(d->m_friendlyDeadFilter.rule == ObjectFilter::RULE_NONE);
			CHECK_FALSE(d->m_friendlyDeadFilter.flag);
			CHECK(d->m_enragedTransitionTime == 78);
			CHECK(d->m_enragedTransitionFX.empty());
			CHECK(d->m_enragedOnBuffFX.empty());
			CHECK(d->m_enragedOffBuffFX.empty());
		}
		else if (n.name == "EnragedBehavior")
		{
			sawModule[1] = true;
			const auto *d = dynamic_cast<const EnragedBehaviorModuleData *>(n.data.get());
			REQUIRE(d);
			CHECK(d->m_enragedLifeTimer == 91.5f);
		}
		else if (n.name == "RampageBehavior")
		{
			sawModule[2] = true;
			const auto *d = dynamic_cast<const RampageBehaviorModuleData *>(n.data.get());
			REQUIRE(d);
			CHECK(d->m_rampageHealthThreshold == 0.42f);
			CHECK(d->m_rampageLifeTimer == 31);
			CHECK(d->m_rampageAngryLifeTimer == 17);
			CHECK(d->m_rampageResetTimer == 19);
			CHECK(d->m_rampageEnemyCheckRange == 201.25f);
			CHECK(d->m_rampageEnemyThreshold == 2);
			CHECK(d->m_requiredUpgrade == std::vector<std::string>{ "Upgrade_TestRampage" });
		}
		else if (n.name == "WargBehavior")
		{
			sawModule[3] = true;
			CHECK(dynamic_cast<const WargBehaviorModuleData *>(n.data.get()) != nullptr);
		}
		else if (n.name == "GloriousChargeUpdate")
		{
			sawModule[4] = true;
			const auto *d = dynamic_cast<const GloriousChargeUpdateModuleData *>(n.data.get());
			REQUIRE(d);
			CHECK(d->m_bonusRadius == 111.25f);
			CHECK(d->m_speechDuration == 67);
			CHECK(d->m_updateInterval == 13);
		}
		else if (n.name == "WoundArrowUpdate")
		{
			sawModule[5] = true;
			const auto *d = dynamic_cast<const WoundArrowUpdateModuleData *>(n.data.get());
			REQUIRE(d);
			CHECK(d->m_fleeDistance == 77.5f);
			CHECK(d->m_forbiddenConditions == 1u);
		}
	}
	CHECK(sawModule[0]);
	CHECK(sawModule[1]);
	CHECK(sawModule[2]);
	CHECK(sawModule[3]);
	CHECK(sawModule[4]);
	CHECK(sawModule[5]);
	CHECK(tt->behaviorModules().nuggets().size() == 6);
}

TEST_CASE("enrage charge modules: force rage, start/stop enrage, rampage, charge allies and wound arrow state survive xfer")
{
	OPENBFME_REQUIRE_START(s);
	SpecialPowerTemplate woundPower; // outlives the live game and the module data that refer to it
	buildtest::Game game;
	std::string error;
	REQUIRE_MESSAGE(buildtest::startGame(*s, "FactionMen", "FactionMordor", 834201, game, &error), error);
	GameLogic &logic = game.live->logic();
	const Player *owner = playerAtStart(logic, 0);
	const Player *enemy = playerAtStart(logic, 4);
	REQUIRE(owner);
	REQUIRE(enemy);
	const Coord3D base = besideFortress(logic, owner);

	ThingTemplate *moduleTemplate = s->world->things().newTemplate("OpenBFMEEnrageChargeTestUnit");
	const ThingTemplate *baseTemplate = s->world->things().findTemplate("GondorFighter");
	REQUIRE(baseTemplate);
	moduleTemplate->copyFrom(baseTemplate);
	auto entData = std::make_shared<EntEnragedUpdateModuleData>();
	auto enragedData = std::make_shared<EnragedBehaviorModuleData>();
	auto rampageData = std::make_shared<RampageBehaviorModuleData>();
	auto wargData = std::make_shared<WargBehaviorModuleData>();
	auto chargeData = std::make_shared<GloriousChargeUpdateModuleData>();
	auto woundData = std::make_shared<WoundArrowUpdateModuleData>();
	enragedData->m_enragedLifeTimer = 91.5f;
	rampageData->m_rampageHealthThreshold = 0.95f;
	rampageData->m_rampageHealthThresholdWasParsed = true;
	rampageData->m_rampageLifeTimer = 31;
	rampageData->m_rampageAngryLifeTimer = 17;
	rampageData->m_rampageResetTimer = 19;
	chargeData->m_bonusRadius = 500.0f;
	chargeData->m_speechDuration = 67;
	chargeData->m_updateInterval = 13;
	woundData->m_fleeDistance = 77.5f;
	woundData->m_forbiddenConditions = 1u;
	woundData->m_specialPowerTemplate = &woundPower;
	addTestModule(*s->world, *moduleTemplate, "EntEnragedUpdate", "TestTag_EntEnrage", entData);
	addTestModule(*s->world, *moduleTemplate, "EnragedBehavior", "TestTag_Enraged", enragedData);
	addTestModule(*s->world, *moduleTemplate, "RampageBehavior", "TestTag_Rampage", rampageData);
	addTestModule(*s->world, *moduleTemplate, "WargBehavior", "TestTag_Warg", wargData);
	addTestModule(*s->world, *moduleTemplate, "GloriousChargeUpdate", "TestTag_Charge", chargeData);
	addTestModule(*s->world, *moduleTemplate, "WoundArrowUpdate", "TestTag_Wound", woundData);
	Object *moduleObject = spawnModuleObject(game, moduleTemplate, owner, Coord3D{ base.x, base.y, base.z }, error);
	REQUIRE_MESSAGE(moduleObject, error);
	EntEnragedUpdate *ent = moduleOf<EntEnragedUpdate>(*moduleObject, "EntEnragedUpdate");
	EnragedBehavior *enraged = moduleOf<EnragedBehavior>(*moduleObject, "EnragedBehavior");
	RampageBehavior *rampage = moduleOf<RampageBehavior>(*moduleObject, "RampageBehavior");
	WargBehavior *warg = moduleOf<WargBehavior>(*moduleObject, "WargBehavior");
	GloriousChargeUpdate *charge = moduleOf<GloriousChargeUpdate>(*moduleObject, "GloriousChargeUpdate");
	WoundArrowUpdate *wound = moduleOf<WoundArrowUpdate>(*moduleObject, "WoundArrowUpdate");
	REQUIRE(ent);
	REQUIRE(enraged);
	REQUIRE(rampage);
	REQUIRE(warg);
	REQUIRE(charge);
	REQUIRE(wound);

	ent->setForceEnraged(true, false);
	ent->update();
	CHECK(ent->isEnraged());
	CHECK(moduleObject->testStatus((unsigned)CombatNames::status("ENRAGED")));
	checkRoundTrip(*ent, [&] {
		ent->setForceCalm(true);
		ent->update();
	});
	CHECK(ent->isEnraged());
	ent->setForceCalm(true);
	ent->update();
	CHECK_FALSE(ent->isEnraged());
	CHECK_FALSE(moduleObject->testStatus((unsigned)CombatNames::status("ENRAGED")));

	enraged->startEnraged();
	CHECK(moduleObject->testStatus((unsigned)CombatNames::status("ENRAGED")));
	CHECK(enraged->enragedFramesLeft() == enragedData->m_enragedLifeTimer);
	checkRoundTrip(*enraged, [&] { enraged->stopEnraged(); });
	enraged->stopEnraged();
	CHECK_FALSE(moduleObject->testStatus((unsigned)CombatNames::status("ENRAGED")));

	BodyModuleInterface *rampageBody = moduleObject->getBodyModule();
	REQUIRE(rampageBody);
	REQUIRE(static_cast<bool>(rampageData));
	DamageInfo hit;
	hit.m_input.m_damageType = DAMAGE_UNRESISTABLE;
	hit.m_input.m_amount = SimMath::mulf32(rampageBody->getHealth(), 0.9f);
	moduleObject->attemptDamage(hit);
	rampage->update();
	CHECK(rampage->rampageFramesLeft() == rampageData->m_rampageLifeTimer);
	CHECK(BitFlagsTest(moduleObject->getWeaponSetFlags(), (unsigned)CombatNames::weaponSetBit("RAMPAGE")));
	checkRoundTrip(*rampage, [&] { rampage->update(); });
	CHECK(rampage->rampageFramesLeft() == rampageData->m_rampageLifeTimer);
	if (rampageData->m_rampageLifeTimer > 0)
	{
		rampage->update();
		CHECK(rampage->rampageFramesLeft() == rampageData->m_rampageLifeTimer - 1);
	}

	checkRoundTrip(*warg, [] {});

	charge->triggerAbilityEffect();
	REQUIRE_FALSE(charge->objectsInRange().empty());
	Object *chargedAlly = logic.findObjectByID(charge->objectsInRange().front());
	REQUIRE(chargedAlly);
	CHECK(chargedAlly->testModelCondition(CombatNames::modelCondition("EMOTION_CELEBRATING")));
	CHECK(chargedAlly->getSpeechLeader() == moduleObject->getID());
	checkRoundTrip(*charge, [&] { charge->update(); });

	REQUIRE(static_cast<bool>(woundData));
	Object *victim = game.live->createObject("GondorFighter", enemy->getPlayerIndex(), Coord3D{ base.x + 600.0f, base.y, base.z }, 0.0f, &error);
	REQUIRE_MESSAGE(victim, error);
	REQUIRE(moduleObject->getAIUpdateInterface());
	REQUIRE(victim->getAIUpdateInterface());
	moduleObject->setModelConditionState(CombatNames::modelCondition("MOUNTED"), true);
	CHECK_FALSE(wound->allowsSpecialPowerUse()); // forbidden when mounted
	moduleObject->setModelConditionState(CombatNames::modelCondition("MOUNTED"), false);
	CHECK(wound->allowsSpecialPowerUse());
	wound->initiateIntentToDoSpecialPower(&woundPower, victim, nullptr, 0u, 0);
	wound->triggerAbilityEffect();
	CHECK(wound->triggered());
	checkRoundTrip(*wound, [&] {
		moduleObject->getAIUpdateInterface()->aiIdle(CMD_FROM_AI);
		wound->update();
	});
	CHECK(wound->triggered());
	moduleObject->getAIUpdateInterface()->aiIdle(CMD_FROM_AI);
	wound->update();
	CHECK_FALSE(wound->triggered());
	CHECK(victim->testModelCondition(CombatNames::modelCondition("PANICKING")));
}
