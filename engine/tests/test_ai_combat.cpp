// OpenBFME unit tests. GPL-3.0.
// Phase 3 Combat (Commander v2): AICombatModel, AIPortfolioSearch, and AITactician.
// Verifies pure integer Lanchester dynamics, trample vs anti-cav CrushRevenge, siege minRange,
// deterministic bounded Portfolio Greedy Search, fog-of-war fairness, and bit-identical save/load.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "CommanderTestUtil.h"
#include "HordeCompleteTestUtil.h"
#include "StartTestUtil.h"

#include "Common/Player.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/AI/AICommands.h"
#include "GameLogic/AI/WeaponCommands.h"
#include "GameLogic/GameLogicDispatch.h"
#include "GameLogic/Module/HeroAbilityModules.h"
#include "GameLogic/Module/StancesBehavior.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/PlayerCommands.h"
#include "GameLogic/SkirmishAI/AIActuator.h"
#include "GameLogic/SkirmishAI/AICombatModel.h"
#include "GameLogic/SkirmishAI/AIFair.h"
#include "GameLogic/SkirmishAI/AIKnowledge.h"
#include "GameLogic/SkirmishAI/AIPortfolioSearch.h"
#include "GameLogic/SkirmishAI/AITactician.h"
#include "GameLogic/SpellCommands.h"
#include "GameLogic/System/ShroudManager.h"
#include "GameLogic/WeaponSetToggle.h"

#include <string>
#include <vector>

namespace
{
const char kCombatUnits[] =
	"Weapon CavCrush\n"
	"  AttackRange = 10\n"
	"  DelayBetweenShots = 500\n"
	"  DamageNugget\n"
	"    Damage = 120\n"
	"    Radius = 15\n"
	"    DamageType = CRUSH\n"
	"    DeathType = CRUSHED\n"
	"  End\n"
	"End\n"
	"Weapon PikeRevenge\n"
	"  AttackRange = 10\n"
	"  DelayBetweenShots = 500\n"
	"  DamageNugget\n"
	"    Damage = 250\n"
	"    Radius = 0\n"
	"    DamageType = SPECIALIST\n"
	"    DeathType = NORMAL\n"
	"  End\n"
	"End\n"
	"Weapon SiegeRock\n"
	"  AttackRange = 450\n"
	"  MinimumAttackRange = 150\n"
	"  DelayBetweenShots = 2000\n"
	"  DamageNugget\n"
	"    Damage = 100\n"
	"    Radius = 30\n"
	"    DamageType = SIEGE\n"
	"    DeathType = NORMAL\n"
	"  End\n"
	"End\n"
	"ChildObject PaidSword Swordsman\n"
	"  BuildCost = 200\n"
	"End\n"
	"ChildObject PaidArcher Archer\n"
	"  BuildCost = 250\n"
	"  CrushableLevel = 0\n"
	"End\n"
	"ChildObject PaidCav Swordsman\n"
	"  BuildCost = 500\n"
	"  CrusherLevel = 2\n"
	"  CrushableLevel = 2\n"
	"  CrushWeapon = CavCrush\n"
	"  LocomotorSet\n"
	"    Locomotor = WalkerLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 90\n"
	"  End\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 400\n"
	"    InitialHealth = 400\n"
	"  End\n"
	"End\n"
	"ChildObject PaidMountable PaidCav\n"
	"  CrusherLevel = 0\n"
	"  MountedCrusherLevel = 2\n"
	"End\n"
	"ChildObject PaidCharger PaidMountable\n"
	"  CrushOnlyWhileCharging = Yes\n"
	"End\n"
	"ChildObject PaidPike Swordsman\n"
	"  KindOf = +PIKE\n"
	"  BuildCost = 300\n"
	"  CrushableLevel = 0\n"
	"  CrushRevengeWeapon = PikeRevenge\n"
	"End\n"
	"ChildObject PaidSiege Archer\n"
	"  BuildCost = 600\n"
	"  WeaponSet\n"
	"    Conditions = None\n"
	"    Weapon = PRIMARY SiegeRock\n"
	"  End\n"
	"End\n";

AICombatModel::Squad makeSquad(GameLogic &logic, const Object &obj)
{
	return AICombatModel::fromTestObject(logic, obj);
}
} // namespace

TEST_CASE("ai combat model: integer math identities are exact")
{
	CHECK(AICombatModel::isqrt64(-5) == 0);
	CHECK(AICombatModel::isqrt64(0) == 0);
	CHECK(AICombatModel::isqrt64(1) == 1);
	CHECK(AICombatModel::isqrt64(15) == 3);
	CHECK(AICombatModel::isqrt64(16) == 4);
	CHECK(AICombatModel::isqrt64(1000000000000LL) == 1000000);
	// up to 2^32 by the table: every square, the number before it and the last one before the next square
	long long wrong = 0;
	for (long long r = 1; r <= 65535; ++r)
	{
		wrong += AICombatModel::isqrt64(r * r - 1) == r - 1 ? 0 : 1;
		wrong += AICombatModel::isqrt64(r * r) == r ? 0 : 1;
		wrong += AICombatModel::isqrt64(r * r + 2 * r) == r ? 0 : 1;
	}
	CHECK(wrong == 0);
	CHECK(AICombatModel::isqrt64(4294967296LL) == 65536);
	CHECK(AICombatModel::dist2d(10, 20, 13, 24) == 5);
	CHECK(AICombatModel::dist2d(-100, 0, 100, 0) == 200);
}

TEST_CASE("ai combat model: estimate predicts Lanchester winner, trample vs pike revenge, and siege minRange")
{
	combattest::CombatWorld w(kCombatUnits);

	// 1. 3 swordsmen vs 1 swordsman -> decisive win for the larger force
	Object *a1 = w.unit("PaidSword", 'A', 400, 480);
	Object *a2 = w.unit("PaidSword", 'A', 400, 500);
	Object *a3 = w.unit("PaidSword", 'A', 400, 520);
	Object *b1 = w.unit("PaidSword", 'B', 520, 500);
	{
		const AICombatModel::Engagement eng = AICombatModel::prepare(
			*w.logic, { makeSquad(*w.logic, *a1), makeSquad(*w.logic, *a2), makeSquad(*w.logic, *a3) }, { makeSquad(*w.logic, *b1) }, 200, 500);
		const AICombatModel::Outcome out = AICombatModel::estimate(eng);
		CHECK(out.ownWins);
		CHECK(out.ownSurvivedPermille > 500); // tolerance: 3v1 Lanchester leaves >50% of the larger side standing
		CHECK(out.enemySurvivedPermille == 0);
	}

	// 2. Cavalry vs crushable archer -> trample allowed; cavalry vs pike -> trample refused and CrushRevenge recorded
	Object *cav = w.unit("PaidCav", 'A', 400, 600);
	Object *arch = w.unit("PaidArcher", 'B', 540, 600);
	Object *pike = w.unit("PaidPike", 'B', 540, 660);
	{
		const AICombatModel::Engagement eng = AICombatModel::prepare(
			*w.logic, { makeSquad(*w.logic, *cav) }, { makeSquad(*w.logic, *arch), makeSquad(*w.logic, *pike) }, 200, 600);
		REQUIRE(eng.canTrampleOE.size() == 2);
		CHECK(eng.canTrampleOE[0] == 1);
		CHECK(eng.trampleBurstOE[0] > 0); // tolerance: positive crush damage burst against crushable archers
		CHECK(eng.canTrampleOE[1] == 0);
		CHECK(eng.crushRevengeEO[1] > 0); // tolerance: anti-cav CrushRevenge weapon records positive retaliation damage
	}

	// 3. Siege minRange: target inside 150u is avoided in favour of target outside minRange
	Object *siege = w.unit("PaidSiege", 'A', 400, 800);
	Object *nearFoe = w.unit("PaidSword", 'B', 460, 800);
	Object *farFoe = w.unit("PaidSword", 'B', 700, 800);
	{
		const AICombatModel::Squad sSq = makeSquad(*w.logic, *siege);
		CHECK(sSq.minRange == 150);
		const AICombatModel::Engagement eng = AICombatModel::prepare(*w.logic, { sSq }, { makeSquad(*w.logic, *nearFoe), makeSquad(*w.logic, *farFoe) }, 200, 800);
		const int tgt = AICombatModel::pickTarget(eng, 0, AICombatModel::Script::FocusBest, { sSq.hp }, { eng.enemy[0].hp, eng.enemy[1].hp }, { sSq.x }, { sSq.y },
			{ eng.enemy[0].x, eng.enemy[1].x }, { eng.enemy[0].y, eng.enemy[1].y });
		CHECK(tgt == 1);
	}
}

TEST_CASE("ai combat model: who has mounted tramples, but not who can only while charging")
{
	combattest::CombatWorld w(kCombatUnits);
	const int mounted = ModelCondition::indexOf("MOUNTED"), charging = ModelCondition::indexOf("CHARGING");
	REQUIRE(mounted != -1);
	REQUIRE(charging != -1);
	Object *rider = w.unit("PaidMountable", 'A', 400, 600);
	Object *charger = w.unit("PaidCharger", 'A', 400, 700);
	CHECK(!makeSquad(*w.logic, *rider).canTrample);
	for (Object *o : { rider, charger })
	{
		o->setModelConditionState(mounted, true);
		o->setModelConditionState(charging, true);
		CHECK(makeSquad(*w.logic, *o).crusher == 2);
	}
	CHECK(makeSquad(*w.logic, *rider).canTrample);
	CHECK(!makeSquad(*w.logic, *charger).canTrample);
}

TEST_CASE("ai portfolio search: deterministic, bounded budget, and selects cavalry trample over frontal brawl")
{
	combattest::CombatWorld w(kCombatUnits);
	Object *cav = w.unit("PaidCav", 'A', 400, 500);
	Object *arch1 = w.unit("PaidArcher", 'B', 560, 480);
	Object *arch2 = w.unit("PaidArcher", 'B', 560, 520);
	const AICombatModel::Engagement eng = AICombatModel::prepare(
		*w.logic, { makeSquad(*w.logic, *cav) }, { makeSquad(*w.logic, *arch1), makeSquad(*w.logic, *arch2) }, 200, 500);

	const AIPortfolioSearch::Plan p1 = AIPortfolioSearch::search(eng);
	const AIPortfolioSearch::Plan p2 = AIPortfolioSearch::search(eng);
	REQUIRE(p1.assignments.size() == 1);
	CHECK(p1.rollouts == p2.rollouts);
	CHECK(p1.expected.score == p2.expected.score);
	CHECK(p1.assignments[0].script == p2.assignments[0].script);
	CHECK(p1.assignments[0].stance == p2.assignments[0].stance);
	CHECK(p1.rollouts <= 4 + AIPortfolioSearch::kPasses * (int)AIPortfolioSearch::kMaxSearchSquads * 7); // tolerance: fixed deterministic search budget
	CHECK(p1.assignments[0].script == AICombatModel::Script::Trample);
}

TEST_CASE("ai tactician: fog-safe orders, crc/xfer round-trip, and closed-set validation")
{
	struct FogWorld : combattest::CombatWorld
	{
		ShroudManager shroud;
		FogWorld() : CombatWorld(kCombatUnits), shroud(*logic)
		{
			shroud.init(40.0f, 1);
			shroud.setExtent(0.0f, 0.0f, 1000.0f, 1000.0f);
			shroud.attach();
			shroud.revealMapForPlayer(playerOf('A')->getPlayerIndex());
		}
		~FogWorld()
		{
			logic->reset();
		}
	};

	FogWorld w;
	const int aliceIdx = w.playerOf('A')->getPlayerIndex();
	Object *own = w.unit("PaidSword", 'A', 400, 500);
	Object *visEnemy = w.unit("PaidArcher", 'B', 490, 500);
	Object *hiddenEnemy = w.unit("PaidArcher", 'B', 900, 900);
	w.shroud.revealCircle(440.0f, 500.0f, 180.0f, 1u << aliceIdx, true);
	w.frames(3);
	CHECK(AIFair::knowledgeOf(*w.logic, *w.playerOf('A'), *visEnemy) == AIFair::Knowledge::Visible);
	CHECK(AIFair::knowledgeOf(*w.logic, *w.playerOf('A'), *hiddenEnemy) == AIFair::Knowledge::Hidden);

	PlayerCommands groups;
	AICommands orders;
	GameLogicDispatch dispatch(*w.logic);
	orders.registerHandlers(dispatch);
	groups.registerHandlers(dispatch);

	AIKnowledge known;
	const AIActuator::Sink sink = [&dispatch](const GameMessage &m) { dispatch.dispatch(m); };
	AIActuator act(*w.logic, *w.playerOf('A'), known, sink);
	AITactician tact;
	tact.setRetreatAnchor(200, 500);

	// Frame 3 is a multiple of kTickPeriod: tactician orders the visible enemy only and never sees the fogged one
	known.update(*w.logic, *w.playerOf('A'));
	CHECK(known.find(visEnemy->getID()) != nullptr);
	CHECK(known.find(hiddenEnemy->getID()) == nullptr);

	tact.think(*w.logic, *w.playerOf('A'), known, act, true);
	REQUIRE(tact.memos().count(own->getID()) == 1);
	CHECK(tact.memos().at(own->getID()).target == visEnemy->getID());
	CHECK(act.messagesSent() > 0); // tolerance: at least selection + attack order sent via AIActuator

	// Verify crc & xfer round-trip bit-equality
	StateHasher hBefore;
	tact.crc(hBefore);
	XferSave save;
	tact.xfer(save);
	const std::vector<std::uint8_t> bytes = save.data();

	AITactician loaded;
	XferLoad load(bytes);
	loaded.xfer(load);
	StateHasher hAfter;
	loaded.crc(hAfter);
	CHECK(hAfter.value() == hBefore.value());

	// Closed-set validation rejects corrupt stance out of 1..3
	XferSave badSave;
	std::uint32_t cnt = 1;
	ObjectID oid = own->getID();
	std::int32_t zero = 0, badStance = 9;
	std::uint32_t uzero = 0;
	badSave.xferUnsignedInt(&cnt);
	badSave.xferObjectID(&oid);
	badSave.xferInt(&zero);      // script
	badSave.xferInt(&badStance); // invalid stance (must be 1..3)
	badSave.xferInt(&zero);
	badSave.xferObjectID(&oid);
	badSave.xferInt(&zero);
	badSave.xferInt(&zero);
	badSave.xferUnsignedInt(&uzero);
	badSave.xferUnsignedInt(&uzero);
	badSave.xferUnsignedInt(&uzero);
	badSave.xferInt(&zero);
	badSave.xferInt(&zero);
	badSave.xferUnsignedInt(&uzero);
	AITactician bad;
	XferLoad badLoad(badSave.data());
	CHECK_THROWS_WITH(bad.xfer(badLoad), "commander: tactician stance 9 is outside 1 .. 3");
}

TEST_CASE("ai combat retail: real StanceTemplates load into AICombatModel and mid-fight save/load is bit-identical")
{
	OPENBFME_REQUIRE_START(s);
	commandertest::Game g(*s, "FactionMen");

	// the modifiers of the loaded StanceTemplates
	const ThingTemplate *fighter = g.logic().things().findTemplate("GondorFighterHorde");
	const ThingTemplate *pike = g.logic().things().findTemplate("RohanSpearmenHorde");
	const ThingTemplate *archer = g.logic().things().findTemplate("GondorArcherHorde");
	const ThingTemplate *hero = g.logic().things().findTemplate("GondorAragornMP");
	REQUIRE(fighter != nullptr);
	REQUIRE(pike != nullptr);
	REQUIRE(archer != nullptr);
	REQUIRE(hero != nullptr);

	Object *fObj = g.logic().newObject(fighter, g.player().getDefaultTeam(), ObjectStatusMaskType{});
	Object *pObj = g.logic().newObject(pike, g.player().getDefaultTeam(), ObjectStatusMaskType{});
	Object *aObj = g.logic().newObject(archer, g.player().getDefaultTeam(), ObjectStatusMaskType{});
	Object *hObj = g.logic().newObject(hero, g.player().getDefaultTeam(), ObjectStatusMaskType{});
	REQUIRE(fObj != nullptr);
	REQUIRE(pObj != nullptr);
	REQUIRE(aObj != nullptr);
	REQUIRE(hObj != nullptr);
	testutil::completeHorde(fObj);
	testutil::completeHorde(pObj);
	testutil::completeHorde(aObj);

	const AICombatModel::Squad fSq = AICombatModel::fromOwnObject(g.logic(), g.player(), *fObj);
	const AICombatModel::Squad pSq = AICombatModel::fromOwnObject(g.logic(), g.player(), *pObj);
	const AICombatModel::Squad aSq = AICombatModel::fromOwnObject(g.logic(), g.player(), *aObj);
	const AICombatModel::Squad hSq = AICombatModel::fromOwnObject(g.logic(), g.player(), *hObj);

	// Fighter: HoldGround beats Battle (849/750); Pike: HoldGround doubles EHP (750/500); Archer: Aggressive +20% (1199/1199); Hero: Battle strictly best
	CHECK(fSq.stanceTakenPm[3] < fSq.stanceTakenPm[1]); // tolerance: HoldGround reduces incoming damage
	CHECK(pSq.stanceTakenPm[3] == 500);
	CHECK(pSq.hasCrushRevenge);
	CHECK(aSq.isRanged);
	CHECK(aSq.stanceDmgPm[2] > aSq.stanceDmgPm[1]); // tolerance: Aggressive increases ranged damage
	CHECK(hSq.isHero);
	CHECK(hSq.memberCount == 1);
	CHECK(hSq.stanceDmgPm[2] < hSq.stanceTakenPm[2]); // tolerance: Hero Aggressive loses efficiency (1100 vs 1299)
	CHECK(hSq.stanceDmgPm[3] < hSq.stanceTakenPm[3]); // tolerance: Hero HoldGround loses efficiency (799 vs 901)

	// Mid-game CommanderBrain (quartermaster + spellbook + tactician) save/load bit-identity
	g.frames(120);
	std::vector<std::uint8_t> saved;
	std::string error;
	REQUIRE_MESSAGE(g.logic().saveSnapshot(saved, &error), error);
	g.frames(120);
	const std::uint32_t expectedHash = g.logic().computeStateHash();

	g.load(saved);
	g.frames(120);
	CHECK(g.logic().computeStateHash() == expectedHash);
}
