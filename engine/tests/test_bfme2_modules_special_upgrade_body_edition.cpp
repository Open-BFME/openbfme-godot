// OpenBFME unit tests: what the special power, special ability, upgrade and aura modules do differently in BFME2 1.06 and RotWK 2.01 (GameLogic/Module/
// ModuleEditionRules.h, docs/EDITIONS.md).
//
// Read in both game.dat files; each test runs the same scene under both editions, and on BFME1 data, which keeps RotWK's rules (docs/BFME1.md, S-5017):
//   * a capture ability is in use from the start of its packing in RotWK (RW 0x851CE3 .. 0x851CFD), once within range in BFME2 (BFME2 0x84EF1B);
//   * a battalion that heals asks its men for the newest hit in RotWK (RW 0x855571), its own body in BFME2 (BFME2 0x852519);
//   * PlayerHealSpecialPower without a target recharges once more in RotWK only (RW 0x8CC5DC; BFME2 0x8C81AE);
//   * the object a MountedTemplate makes takes the old one's team in RotWK only (RW 0x8B156D; BFME2 0x8ADE7D .. 0x8ADEFA);
//   * UnitCost and TriggerModelCondition are RotWK's (RW 0x82D622, 0x85521F, 0x853913; BFME2 0x81CD14, 0x8521E3, 0x8508B7).
// No game files are needed.

#include "doctest.h"
#include "CombatTestUtil.h"

#include "Common/GameEdition.h"
#include "Common/SpecialPower.h"
#include "Common/Team.h"
#include "GameLogic/ActionManager.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Module/HeroModules.h"
#include "GameLogic/Module/ModuleEditionRules.h"
#include "GameLogic/Module/SpecialAbilityModules.h"
#include "GameLogic/Module/SpecialPowerModules.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"

#include <memory>
#include <string>
#include <vector>

using namespace combattest;

namespace
{
const char kModulePowers[] = R"ini(
SpecialPower MerCapture
 Enum = SPECIAL_INFANTRY_CAPTURE_BUILDING
 ReloadTime = 0
End
SpecialPower MerLotus
 Enum = SPECIAL_BLACKLOTUS_CAPTURE_BUILDING
 ReloadTime = 0
End
SpecialPower MerPlain
 Enum = SPECIAL_AT_VISIBLE_OBJECT
 ReloadTime = 0
End
SpecialPower MerHeal
 Enum = SPECIAL_GENERAL_TARGETLESS
 ReloadTime = 6000
End
SpecialPower MerMount
 Enum = SPECIAL_TOGGLE_MOUNTED
 ReloadTime = 1000
End
SpecialPower MerCostTwo
 Enum = SPECIAL_GENERAL_TARGETLESS
 ReloadTime = 0
 UnitCost = 2
End
SpecialPower MerCostFour
 Enum = SPECIAL_GENERAL_TARGETLESS
 ReloadTime = 0
 UnitCost = 4
End
)ini";

// an ability of `power`, 400 ms to unpack, used from 50 away; `extra` are more of its rows
std::string ability(const std::string &tag, const std::string &power, const std::string &extra = "")
{
	return " Behavior = SpecialPowerModule ModuleTag_SP" + tag + "\n  SpecialPowerTemplate = " + power + "\n  UpdateModuleStartsAttack = Yes\n End\n" +
		" Behavior = SpecialAbilityUpdate ModuleTag_SA" + tag + "\n  SpecialPowerTemplate = " + power + "\n" +
		"  StartAbilityRange = 50\n  UnpackTime = 400\n  PreparationTime = 200\n  PackTime = 200\n  IgnoreFacingCheck = Yes\n" + extra + " End\n";
}

const char kWalker[] = R"ini(
 KindOf = INFANTRY SELECTABLE CAN_ATTACK SCORE
 Geometry = CYLINDER
 GeometryMajorRadius = 8
 GeometryMinorRadius = 8
 GeometryHeight = 20
 Body = ActiveBody ModuleTag_Body
  MaxHealth = 500
 End
 Behavior = AIUpdateInterface ModuleTag_AI
 End
 LocomotorSet
  Locomotor = WalkerLoco
  Condition = SET_NORMAL
  Speed = 30
 End
)ini";

const char kHordeShape[] = R"ini(
 KindOf = HORDE MELEE_HORDE SELECTABLE CAN_ATTACK
 Geometry = BOX
 GeometryMajorRadius = 20
 GeometryMinorRadius = 30
 GeometryHeight = 20
 Body = ImmortalBody ModuleTag_Body
  MaxHealth = 1
 End
 Behavior = HordeAIUpdate ModuleTag_AI
 End
 Behavior = HordeContain ModuleTag_Contain
  RankInfo = RankNumber:1 UnitType:Dummy Position:X:10 Y:0 Position:X:10 Y:20 Position:X:10 Y:-20
  InitialPayload = Dummy 3
 End
 LocomotorSet
  Locomotor = HordeLoco
  Condition = SET_NORMAL
  Speed = 50
 End
)ini";

const char kHealers[] = R"ini(
 Behavior = AutoHealBehavior ModuleTag_Heal
  StartsActive = Yes
  HealingAmount = 10
  HealingDelay = 1000
  Radius = 300
  HealOnlyIfNotUnderAttack = Yes
  KindOf = CAVALRY
 End
)ini";

std::string moduleObjects()
{
	const std::string walker = kWalker, horde = kHordeShape;
	return "Object MerCaster\n" + walker + ability("A", "MerCapture") + ability("B", "MerLotus") + ability("C", "MerPlain") + "End\n" +
		"Object MerShower\n" + walker + ability("A", "MerPlain", "  TriggerModelCondition = ModelConditionState:USER_1\n  TriggerModelConditionDuration = 5\n") + "End\n" +
		"Object MerPaidHorde\n" + horde + ability("A", "MerCostTwo") + ability("B", "MerCostFour") + "End\n" +
		"Object MerHealHorde\n" + horde + kHealers + "End\n" +
		"Object MerHealMan\n" + walker + kHealers + "End\n" +
		"Object MerPatient\n KindOf = CAVALRY SELECTABLE\n Body = ActiveBody ModuleTag_Body\n  MaxHealth = 300\n End\nEnd\n" +
		"Object MerBook\n KindOf = SELECTABLE\n Body = ActiveBody ModuleTag_Body\n  MaxHealth = 100\n End\n"
		" Behavior = PlayerHealSpecialPower ModuleTag_Heal\n  SpecialPowerTemplate = MerHeal\n  HealAffects = CAVALRY\n  HealAsPercent = No\n  HealAmount = 25\n  HealRadius = 100\n End\nEnd\n"
		"Object MerRider\n" + walker + " Behavior = SpecialPowerModule ModuleTag_Power\n  SpecialPowerTemplate = MerMount\n  UpdateModuleStartsAttack = Yes\n End\n"
		" Behavior = ToggleMountedSpecialAbilityUpdate ModuleTag_Mount\n  SpecialPowerTemplate = MerMount\n  MountedTemplate = MerHorseman\n  UnpackTime = 0\n"
		"  PreparationTime = 1\n  PackTime = 0\n  IgnoreFacingCheck = Yes\n End\nEnd\n"
		"Object MerHorseman\n" + walker + "End\n";
}

struct ModuleWorld : CombatWorld
{
	SpecialPowerStore powers;
	SpecialPowerStore *savedPowers = TheSpecialPowerStore;

	explicit ModuleWorld(GameEdition edition, bool bfme1 = false)
		: CombatWorld("", 100, bfme1)
	{
		logic->setEdition(edition);
		TheSpecialPowerStore = &powers;
		w.fx.env.blocks.registerBlock("SpecialPower", [](INI *i) { SpecialPowerStore::parseSpecialPowerDefinitionGlobal(i); });
		for (const std::string &text : { std::string(kModulePowers), moduleObjects() })
		{
			const std::string err = w.load(text, INI_LOAD_OVERWRITE, "module_editions.ini");
			REQUIRE_MESSAGE(err.empty(), err);
		}
		combat().setAutoAcquireEnabled(false);
	}
	~ModuleWorld()
	{
		logic->reset();
		TheSpecialPowerStore = savedPowers;
	}
	const SpecialPowerTemplate *power(const std::string &name)
	{
		const SpecialPowerTemplate *t = powers.findSpecialPowerTemplate(name);
		REQUIRE_MESSAGE(t, name);
		return t;
	}
	SpecialAbilityUpdate *abilityOf(Object *o, const std::string &name)
	{
		for (const auto &m : o->modules())
		{
			auto *u = dynamic_cast<SpecialAbilityUpdate *>(m.get());
			if (u && u->abilityData()->m_specialPowerTemplate == power(name))
			{
				return u;
			}
		}
		REQUIRE_MESSAGE(false, name);
		return nullptr;
	}
	void start(Object *o, const std::string &name, Object *target)
	{
		abilityOf(o, name)->initiateIntentToDoSpecialPower(power(name), target, nullptr, 0, 0);
	}
	static void hit(Object *o, float amount, int subType = 0, ObjectID source = INVALID_ID, bool kill = false)
	{
		DamageInfo d;
		d.m_input.m_amount = amount;
		d.m_input.m_damageType = DAMAGE_UNRESISTABLE;
		d.m_input.m_damageSubType = subType;
		d.m_input.m_sourceID = source;
		d.m_input.m_kill = kill;
		o->attemptDamage(d);
	}
};

// the three games a rule is tested in: BFME1's data keeps RotWK's rules
struct Game
{
	const char *name;
	GameEdition edition;
	bool bfme1;
	bool rotwkRules() const { return edition == GameEdition::RotWK201; }
};
const Game kGames[] = { { "BFME2 1.06", GameEdition::BFME2_106, false }, { "RotWK 2.01", GameEdition::RotWK201, false }, { "BFME1", GameEdition::RotWK201, true } };
} // namespace

TEST_CASE("module editions: a capture on its way is in use in RotWK, so a new order breaks it off; BFME2 1.06 lets it go on until it is within range")
{
	for (const Game &g : kGames)
	{
		const std::string game = g.name;
		CAPTURE(game);
		for (const std::string power : { "MerCapture", "MerLotus", "MerPlain" })
		{
			CAPTURE(power);
			ModuleWorld w(g.edition, g.bfme1);
			Object *caster = w.unit("MerCaster", 'A', 200.0f, 300.0f);
			Object *target = w.unit("MerPatient", 'B', 400.0f, 300.0f); // 200 away: 150 to walk at 30 per second
			w.frames(2);
			SpecialAbilityUpdate *u = w.abilityOf(caster, power);
			w.start(caster, power, target);
			w.frames(3);
			REQUIRE(u->isActive());
			const bool inUse = g.rotwkRules() && power != "MerPlain"; // only the two capture types have the test
			CHECK(u->isPowerCurrentlyInUse() == inUse);
			caster->abortAbilitiesInUse();
			CHECK(u->isActive() == !inUse);
			if (inUse)
			{
				continue;
			}
			// on arrival every ability is in use in both games
			for (int i = 0; i < 100 && !u->isPowerCurrentlyInUse(); ++i)
			{
				w.frames(1);
			}
			CHECK(u->isPowerCurrentlyInUse());
			CHECK(u->abilitiesTriggered() == 0u);
			caster->abortAbilitiesInUse();
			CHECK_FALSE(u->isActive());
		}
	}
}

TEST_CASE("module editions: a healing battalion stops when its men are hit in RotWK; BFME2 1.06 only looks at the battalion object's own body")
{
	for (const Game &g : kGames)
	{
		const std::string game = g.name;
		CAPTURE(game);
		for (const bool battalion : { true, false })
		{
			CAPTURE(battalion);
			ModuleWorld w(g.edition, g.bfme1);
			Object *healer = w.unit(battalion ? "MerHealHorde" : "MerHealMan", 'A', 300.0f, 300.0f);
			Object *patient = w.unit("MerPatient", 'A', 380.0f, 380.0f);
			w.frames(10);
			ModuleWorld::hit(patient, 200.0f);
			REQUIRE(w.health(patient) == 100.0f);
			auto *heal = dynamic_cast<AutoHealBehavior *>(healer->findModule("AutoHealBehavior"));
			REQUIRE(heal);
			// three frames after a pulse, so the next one (HealingDelay 1000 ms = 5 frames) falls two frames after the hits
			const auto pulseAfter = [&](const std::vector<Object *> &victims) {
				const unsigned before = heal->heals();
				for (int i = 0; i < 20 && heal->heals() == before; ++i)
				{
					w.frames(1);
				}
				REQUIRE(heal->heals() == before + 1u);
				w.frames(3);
				for (Object *v : victims)
				{
					ModuleWorld::hit(v, 10.0f);
				}
				const float health = w.health(patient);
				w.frames(3);
				return w.health(patient) - health;
			};
			CHECK(pulseAfter({}) == 10.0f);
			if (battalion)
			{
				const std::vector<Object *> men = w.membersOf(healer);
				REQUIRE(men.size() == 3u);
				CHECK(pulseAfter(men) == (g.rotwkRules() ? 0.0f : 10.0f));
				w.frames(5);
				CHECK(pulseAfter({}) == 10.0f); // the old hits no longer count
			}
			// the healer's own body: both games for a single man; for a battalion BFME2 alone
			CHECK(pulseAfter({ healer }) == (battalion && g.rotwkRules() ? 10.0f : 0.0f));
		}
	}
}

TEST_CASE("module editions: a heal without a target recharges a paused power once more in RotWK; BFME2 1.06 keeps its timer")
{
	for (const Game &g : kGames)
	{
		const std::string game = g.name;
		CAPTURE(game);
		for (const bool paused : { true, false })
		{
			CAPTURE(paused);
			ModuleWorld w(g.edition, g.bfme1);
			Object *patient = w.unit("MerPatient", 'A', 320.0f, 300.0f);
			Object *book = w.unit("MerBook", 'A', 300.0f, 300.0f);
			auto *heal = dynamic_cast<PlayerHealSpecialPower *>(book->findModule("PlayerHealSpecialPower"));
			REQUIRE(heal);
			w.frames(2);
			const unsigned began = w.logic->getFrame();
			heal->startPowerRecharge(1.0f);
			CHECK(heal->getReadyFrame() == began + 30u); // ReloadTime 6000 ms = 30 frames
			if (paused)
			{
				heal->pauseCountdown(true);
			}
			ModuleWorld::hit(patient, 100.0f);
			w.frames(7);
			const unsigned now = w.logic->getFrame();
			REQUIRE(now == began + 7u);
			// a paused power shows its time as it stood
			CHECK(heal->getReadyFrame() == (paused ? now + 30u : began + 30u));
			const float before = w.health(patient);
			heal->doSpecialPower(0);
			CHECK(w.health(patient) == before + 25.0f); // the heal does not ask the gate, in either game
			CHECK(heal->triggers() == (paused ? 0u : 1u));
			// unpaused, the trigger has recharged it already: the second one changes nothing
			CHECK(heal->getReadyFrame() == (!paused ? now + 30u : g.rotwkRules() ? now + 30u + 7u : now + 30u));
		}
	}
}

TEST_CASE("module editions: the horseman a rider becomes keeps his team in RotWK; BFME2 1.06 leaves him in his player's default team")
{
	for (const Game &g : kGames)
	{
		const std::string game = g.name;
		CAPTURE(game);
		ModuleWorld w(g.edition, g.bfme1);
		TeamFactory &teams = w.logic->players().teams();
		Player *alice = w.playerOf('A');
		TeamPrototype *proto = teams.initTeam("MerRaiders", alice, false);
		REQUIRE(proto);
		Team *raiders = teams.createTeam(proto, true);
		REQUIRE(raiders);
		REQUIRE(raiders != alice->getDefaultTeam());
		Object *rider = w.spawn("MerRider", 300.0f, 300.0f, 0.0f, raiders);
		rider->setName("Mer");
		ModuleWorld::hit(rider, 120.0f);
		const ObjectID id = rider->getID();
		w.frames(2);
		w.start(rider, "MerMount", nullptr);
		for (int i = 0; i < 20 && w.byId(id); ++i)
		{
			w.frames(1);
		}
		REQUIRE(w.byId(id) == nullptr);
		Object *horseman = nullptr;
		for (Object *o = w.logic->getFirstObject(); o; o = o->getNextObject())
		{
			if (o->getProducerID() == id)
			{
				REQUIRE(horseman == nullptr);
				horseman = o;
			}
		}
		REQUIRE(horseman);
		CHECK(horseman->getTemplate()->getName() == "MerHorseman");
		CHECK(horseman->getTeam() == (g.rotwkRules() ? raiders : alice->getDefaultTeam()));
		// both games hand on the name and the health
		CHECK(horseman->getName() == "Mer");
		CHECK(w.health(horseman) == 380.0f);
		CHECK(horseman->getControllingPlayer() == alice);
	}
}

TEST_CASE("module editions: UnitCost refuses a small battalion and takes men from a large one in RotWK; BFME2 1.06 has no such cost")
{
	for (const Game &g : kGames)
	{
		const std::string game = g.name;
		CAPTURE(game);
		ModuleWorld w(g.edition, g.bfme1);
		Object *horde = w.unit("MerPaidHorde", 'A', 300.0f, 300.0f);
		w.frames(3);
		const auto men = [&] { return (int)w.hordeOf(horde)->payloadCount(); };
		REQUIRE(men() == 3);
		// the order itself
		CHECK(ActionManager::canDoSpecialPower(*horde, w.power("MerCostTwo")));
		CHECK(ActionManager::canDoSpecialPower(*horde, w.power("MerCostFour")) == !g.rotwkRules());
		// the trigger: four men are too many, so the ability ends without it
		w.start(horde, "MerCostFour", nullptr);
		w.frames(12);
		CHECK(w.abilityOf(horde, "MerCostFour")->abilitiesTriggered() == (g.rotwkRules() ? 0u : 1u));
		CHECK_FALSE(w.abilityOf(horde, "MerCostFour")->isActive());
		CHECK(men() == 3);
		// two men pay
		w.start(horde, "MerCostTwo", nullptr);
		w.frames(12);
		CHECK(w.abilityOf(horde, "MerCostTwo")->abilitiesTriggered() == 1u);
		CHECK(men() == (g.rotwkRules() ? 1 : 3));
	}
}

TEST_CASE("module editions: TriggerModelCondition shows while an ability unpacks in RotWK; BFME2 1.06 has no such step")
{
	for (const Game &g : kGames)
	{
		const std::string game = g.name;
		CAPTURE(game);
		ModuleWorld w(g.edition, g.bfme1);
		Object *caster = w.unit("MerShower", 'A', 300.0f, 300.0f);
		w.frames(2);
		const int user1 = CombatNames::modelCondition("USER_1");
		REQUIRE(user1 >= 0); // tolerance: the index itself is checked by the name list's own test
		const auto framesShown = [&] {
			int n = 0;
			for (int i = 0; i < 20; ++i)
			{
				w.frames(1);
				n += caster->testModelCondition(user1) ? 1 : 0;
			}
			return n;
		};
		w.start(caster, "MerPlain", nullptr);
		CHECK(framesShown() == (g.rotwkRules() ? 5 : 0)); // TriggerModelConditionDuration is in frames
		CHECK(w.abilityOf(caster, "MerPlain")->abilitiesTriggered() == 1u);
	}
}
