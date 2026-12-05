// OpenBFME. Lane COMBINE-1: CombineHordeSpecialPower (RW 0x8CCCB4), AIUpdateInterface::aiCombine (RW 0x770F43 -> 0x664533), ActionManager::canCombine
// (RW 0x82C254), AICombineState (state 60, RW 0x747B4F / 0x751716 / 0x74D433) and HordeContain::canCombineWith / combine (RW 0x871D41 / 0x876481) on
// synthetic data. S-001 applies to RW.
#include "doctest.h"
#include "CombatTestUtil.h"
#include "Horde2TestUtil.h"

#include "Common/SpecialPower.h"
#include "Common/Thing/ThingTemplate.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/AI/AICombineState.h"
#include "GameLogic/Combat/CombatQueries.h"
#include "GameLogic/ActionManager.h"
#include "GameLogic/ExperienceLevels.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/CombineHordeSpecialPower.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Module/HordeContain.h"
#include "GameLogic/Object/Contain/HordeContainCore.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/ExperienceTracker.h"

#include <list>
#include <string>

using namespace combattest;

namespace
{
const char kCarrierBody[] =
	"  KindOf = INFANTRY SELECTABLE HORDE_BANNER_CARRIER\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 8\n"
	"  GeometryMinorRadius = 8\n"
	"  GeometryHeight = 20\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"  LocomotorSet\n"
	"    Locomotor = WalkerLoco\n"
	"    Condition = SET_NORMAL\n"
	"    Speed = 55\n"
	"  End\n";

std::string hordeObject(const char *name, const char *extra, const char *kindOf = "HORDE MELEE_HORDE LARGE_RECTANGLE_PATHFIND SELECTABLE CAN_ATTACK")
{
	return std::string("Object ") + name +
		"\n"
		"  KindOf = " + kindOf + "\n"
		"  Geometry = BOX\n"
		"  GeometryMajorRadius = 30\n"
		"  GeometryMinorRadius = 45\n"
		"  GeometryHeight = 20\n"
		"  Body = ImmortalBody ModuleTag_Body\n"
		"    MaxHealth = 1\n"
		"  End\n"
		"  Behavior = HordeAIUpdate ModuleTag_AI\n"
		"  End\n"
		"  Behavior = HordeContain ModuleTag_Contain\n"
		"    RankInfo = RankNumber:1 UnitType:Swordsman Position:X:50 Y:0 Position:X:50 Y:20 Position:X:50 Y:-20\n"
		"    Slots = 3\n"
		"    InitialPayload = Swordsman 3\n" +
		extra +
		"  End\n"
		"  LocomotorSet\n"
		"    Locomotor = HordeLoco\n"
		"    Condition = SET_NORMAL\n"
		"    Speed = 50\n"
		"  End\n"
		"End\n";
}

std::string combineObjects()
{
	std::string s =
		"SpecialPower TestCombinePower\n Enum = SPECIAL_GENERAL_TARGETLESS\n ReloadTime = 10000\nEnd\n"
		// the carrier with the power (ScanRange set) and one with the default ScanRange
		"Object CombineBannerman\n";
	s += kCarrierBody;
	s += "  Behavior = CombineHordeSpecialPower ModuleTag_Combine\n    SpecialPowerTemplate = TestCombinePower\n    ScanRange = 400\n  End\nEnd\n";
	s += "Object CombineDefault\n";
	s += kCarrierBody;
	s += "  Behavior = CombineHordeSpecialPower ModuleTag_Combine\n    SpecialPowerTemplate = TestCombinePower\n  End\nEnd\n";
	s += "Object CombineLeader\n";
	s += kCarrierBody;
	s += "End\n";
	// BannerCarrierMinLevel 5: the horde makes no carrier of its own at the ranks used here (HordeBanner: MinLevel < rank)
	s += hordeObject("CombineHorde",
		"    BannerCarriersAllowed = CombineBannerman\n"
		"    BannerCarrierPosition = UnitType:Swordsman Pos:X:10.0 Y:0.0\n"
		"    BannerCarrierMinLevel = 5\n");
	s += hordeObject("CombineLeaderHorde",
		"    LeadersAllowed = CombineLeader\n"
		"    LeaderPosition = X:60 Y:0 Z:0\n");
	s += hordeObject("CombineComboHorde", "    ComboHorde = Target:CombineHorde Result:CombineHorde\n");
	// a HordeContain on an object without KindOf HORDE: its contain accepts the carrier, only the scan's KindOf filter (RW 0x797E8D) leaves it out
	s += hordeObject("CombineNotHorde",
		"    BannerCarriersAllowed = CombineBannerman\n"
		"    BannerCarrierPosition = UnitType:Swordsman Pos:X:10.0 Y:0.0\n"
		"    BannerCarrierMinLevel = 5\n",
		"MELEE_HORDE LARGE_RECTANGLE_PATHFIND SELECTABLE CAN_ATTACK");
	// carriers allowed but no BannerCarrierPosition: RW 0x86D66D finds no record, the join returns at RW 0x876420
	s += hordeObject("CombineNoPositionHorde",
		"    BannerCarriersAllowed = CombineBannerman\n"
		"    BannerCarrierMinLevel = 5\n");
	// two formations of one horde (AlternateFormation, RW 0x875FB2), both taking a leader and the carrier
	s += hordeObject("CombineFormationA",
		"    AlternateFormation = CombineFormationB\n"
		"    ThisFormationIsTheMainFormation = Yes\n"
		"    LeadersAllowed = CombineLeader\n"
		"    LeaderPosition = X:60 Y:0 Z:0\n"
		"    BannerCarriersAllowed = CombineBannerman\n"
		"    BannerCarrierPosition = UnitType:Swordsman Pos:X:10.0 Y:0.0\n"
		"    BannerCarrierMinLevel = 5\n");
	s += hordeObject("CombineFormationB",
		"    AlternateFormation = CombineFormationA\n"
		"    ThisFormationIsTheMainFormation = No\n"
		"    LeadersAllowed = CombineLeader\n"
		"    LeaderPosition = X:60 Y:0 Z:0\n"
		"    BannerCarriersAllowed = CombineBannerman\n"
		"    BannerCarrierPosition = UnitType:Swordsman Pos:X:-10.0 Y:0.0\n"
		"    BannerCarrierMinLevel = 5\n");
	return s;
}

struct CombineWorld : CombatWorld
{
	SpecialPowerStore powers;
	SpecialPowerStore *previousPowers = TheSpecialPowerStore;
	ExperienceLevelSystem levels;
	ExperienceLevelSystem *previousLevels = TheExperienceLevelSystem;
	CombineWorld()
	{
		TheSpecialPowerStore = &powers;
		TheExperienceLevelSystem = &levels;
		w.fx.env.blocks.registerBlock("SpecialPower", [](INI *ini) { SpecialPowerStore::parseSpecialPowerDefinitionGlobal(ini); });
		levels.registerBlocks(w.fx.env.blocks);
		std::string error = w.load(combineObjects());
		REQUIRE_MESSAGE(error.empty(), error);
		error = w.load(
			// Object::initObject gains the first level (RW 0x693F1B), so both start at rank 1
			"ExperienceLevel CombineHorde1\n TargetNames = CombineHorde\n RequiredExperience = 10\n Rank = 1\nEnd\n"
			"ExperienceLevel CombineHorde2\n TargetNames = CombineHorde\n RequiredExperience = 20\n Rank = 2\nEnd\n"
			"ExperienceLevel CombineHorde3\n TargetNames = CombineHorde\n RequiredExperience = 30\n Rank = 3\nEnd\n"
			"ExperienceLevel CombineBannerman1\n TargetNames = CombineBannerman\n RequiredExperience = 10\n Rank = 1\nEnd\n"
			"ExperienceLevel CombineBannerman2\n TargetNames = CombineBannerman\n RequiredExperience = 20\n Rank = 2\nEnd\n"
			"ExperienceLevel CombineBannerman3\n TargetNames = CombineBannerman\n RequiredExperience = 30\n Rank = 3\nEnd\n"
			"ExperienceLevel CombineLeaderHorde1\n TargetNames = CombineLeaderHorde\n RequiredExperience = 10\n Rank = 1\nEnd\n"
			"ExperienceLevel CombineLeaderHorde2\n TargetNames = CombineLeaderHorde\n RequiredExperience = 20\n Rank = 2\nEnd\n");
		REQUIRE_MESSAGE(error.empty(), error);
		combat().setAutoAcquireEnabled(false);
	}
	~CombineWorld()
	{
		TheSpecialPowerStore = previousPowers;
		TheExperienceLevelSystem = previousLevels;
	}
	unsigned hits(const char *prefix)
	{
		unsigned n = 0;
		for (const auto &kv : logic->notedStopHits())
		{
			n += kv.first.rfind(prefix, 0) == 0 ? kv.second : 0;
		}
		return n;
	}
};

HordeContain *hc(Object *h)
{
	return dynamic_cast<HordeContain *>(h->getContain());
}

CombineHordeSpecialPower *power(Object *o)
{
	return dynamic_cast<CombineHordeSpecialPower *>(o->findModule("CombineHordeSpecialPower"));
}

unsigned state(Object *o)
{
	return o->getAIUpdateInterface()->currentStateId();
}

ObjectID goal(Object *o)
{
	return o->getAIUpdateInterface()->stateMachine().goalObjectID();
}

int rank(Object *o)
{
	return o->getExperienceTracker()->getRank();
}
} // namespace

TEST_CASE("combine horde: ScanRange parses (+ 0x7C, default 100)")
{
	CombineWorld w;
	Object *set = w.unit("CombineBannerman", 'A', 300, 300);
	Object *byDefault = w.unit("CombineDefault", 'A', 340, 300);
	REQUIRE(power(set));
	REQUIRE(power(byDefault));
	CHECK(power(set)->data().m_scanRange == 400.0f);
	CHECK(power(byDefault)->data().m_scanRange == 100.0f); // RW 0xBD88D8
}

TEST_CASE("combine horde: the power picks the nearest horde that accepts the carrier, skips the others, starts its recharge and orders AI_COMBINE")
{
	CombineWorld w;
	Object *carrier = w.unit("CombineBannerman", 'A', 300, 300);
	Object *enemy = w.unit("CombineHorde", 'B', 380, 300);  // 80 away: another player (filter RW 0xC10E38; canCombineWith refuses it too, RW 0x871DEC)
	Object *full = w.unit("CombineHorde", 'A', 300, 400);   // 100 away: its banner slot is held (RW 0x86C826)
	Object *veteran = w.unit("CombineHorde", 'A', 180, 300); // 120 away: rank 2 (RW 0x871E35: rank at most 1)
	Object *dead = w.unit("CombineHorde", 'A', 300, 160);   // 140 away: effectively dead (filter RW 0xC10E20)
	Object *farther = w.unit("CombineHorde", 'A', 100, 500); // about 283 away: valid, made before `nearest` (the scan sorts near to far, not by id)
	Object *nearest = w.unit("CombineHorde", 'A', 420, 420); // about 170 away: valid
	Object *notHorde = w.unit("CombineNotHorde", 'A', 300, 240); // 60 away: its contain would take the carrier, but it is no HORDE
	w.frames(2);
	REQUIRE(enemy);
	REQUIRE(farther);
	// the held slot: another carrier joined `full` directly (combine with the flag: no rank test and no XP for the horde, RW 0x87655A / 0x876451)
	Object *other = w.unit("CombineBannerman", 'A', 600, 600);
	REQUIRE(rank(full) == 1);
	hc(full)->combine(other, hc(full)->firstMember(), true);
	REQUIRE(hc(full)->bannerCarrier() == other->getID());
	REQUIRE(rank(full) == 1);
	ExperienceTrackerTestAccess::setRank(*veteran->getExperienceTracker(), 2); // `jle`: rank 2 is above 1
	dead->friend_setEffectivelyDead(true);
	// what each horde says (RW 0x871D41)
	CHECK_FALSE(hc(enemy)->canCombineWith(carrier));
	CHECK_FALSE(hc(full)->canCombineWith(carrier));
	CHECK_FALSE(hc(veteran)->canCombineWith(carrier));
	CHECK(hc(dead)->canCombineWith(carrier)); // the horde's own death is the scan's filter, not canCombineWith's
	CHECK(hc(nearest)->canCombineWith(carrier));
	CHECK(hc(farther)->canCombineWith(carrier));
	CHECK(hc(notHorde)->canCombineWith(carrier)); // only the scan's KindOf filter leaves it out
	CHECK(ActionManager::canCombine(carrier, nearest, CMD_FROM_AI));
	CHECK(ActionManager::canCombine(nearest, carrier, CMD_FROM_AI)); // either order: the horde side decides (RW 0x82C288 / 0x82C2A8)
	CHECK_FALSE(ActionManager::canCombine(carrier, carrier, CMD_FROM_AI));

	CombineHordeSpecialPower *p = power(carrier);
	REQUIRE(p);
	p->doSpecialPower(0);
	// RW 0x8CCCE6: startPowerRecharge(1.0): ReloadTime 10000 ms = 50 logic frames (5 per second) from now
	CHECK(p->rechargeLength() == 50u);
	CHECK(p->getReadyFrame() == w.logic->getFrame() + 50u);
	CHECK(state(carrier) == (unsigned)AI_COMBINE);
	CHECK(goal(carrier) == nearest->getID());
	dead->friend_setEffectivelyDead(false);
}

TEST_CASE("combine horde: no valid horde in ScanRange leaves the AI idle")
{
	CombineWorld w;
	Object *carrier = w.unit("CombineDefault", 'A', 300, 300);
	w.unit("CombineHorde", 'A', 300, 450); // 150 away, ScanRange 100
	w.frames(2);
	power(carrier)->doSpecialPower(0);
	CHECK(state(carrier) == (unsigned)AI_IDLE);
}

TEST_CASE("combine horde: the carrier walks to the horde, joins within 50 (edge, squared 2500) and the combine state ends; the horde gains a level and the carrier "
		  "takes its rank")
{
	CombineWorld w;
	Object *carrier = w.unit("CombineBannerman", 'A', 300, 300);
	Object *h = w.unit("CombineHorde", 'A', 300, 560);
	w.frames(2);
	REQUIRE(rank(h) == 1);
	REQUIRE(rank(carrier) == 1);
	const int membersBefore = (int)hc(h)->getContainCount();
	const unsigned joinsBefore = w.hits("[S-6005]");
	power(carrier)->doSpecialPower(0);
	REQUIRE(state(carrier) == (unsigned)AI_COMBINE);
	REQUIRE(goal(carrier) == h->getID());
	w.frames(5);
	CHECK(carrier->getContainedBy() == nullptr); // still walking: about 260 to go at speed 55
	CHECK(state(carrier) == (unsigned)AI_COMBINE);

	// the state saved and loaded mid-walk (lane SAVE-4c layout: version, the goal, the move)
	{
		XferSave save;
		carrier->getAIUpdateInterface()->xferAIState(save);
		XferLoad load(save.data());
		carrier->getAIUpdateInterface()->xferAIState(load);
		CHECK(load.atEnd());
		CHECK(state(carrier) == (unsigned)AI_COMBINE);
		CHECK(goal(carrier) == h->getID());
	}

	bool joined = false;
	for (int f = 0; f < 600 && !joined; ++f)
	{
		w.frames(1);
		joined = carrier->getContainedBy() == h;
	}
	REQUIRE(joined);
	CHECK(hc(h)->bannerCarrier() == carrier->getID());
	CHECK((int)hc(h)->getContainCount() == membersBefore + 1);
	CHECK(w.hits("[S-6005]") == joinsBefore + 1);
	// RW 0x876459: the horde's gainExpForLevel(1); RW 0x87645E: the carrier gains the difference
	CHECK(rank(h) == 2);
	CHECK(rank(carrier) == 2);
	// next update: canCombine refuses (both in the same horde, RW 0x82C27C) -> failure -> AI_IDLE; the horde then holds the carrier as its other members
	w.frames(2);
	CHECK(state(carrier) != (unsigned)AI_COMBINE); // tolerance: which state the horde gives its members is HordeContain's, checked on the next line
	CHECK(state(carrier) == state(hc(h)->firstMember()));
	CHECK_FALSE(hc(h)->canCombineWith(carrier));
}

TEST_CASE("combine horde: the target horde dies during the walk and the state ends idle")
{
	CombineWorld w;
	Object *carrier = w.unit("CombineBannerman", 'A', 300, 300);
	Object *h = w.unit("CombineHorde", 'A', 300, 560);
	w.frames(2);
	power(carrier)->doSpecialPower(0);
	REQUIRE(state(carrier) == (unsigned)AI_COMBINE);
	w.frames(3);
	h->friend_setEffectivelyDead(true);
	w.frames(2);
	CHECK(state(carrier) == (unsigned)AI_IDLE); // RW 0x747B6E: a dead goal -> failure
	CHECK(carrier->getContainedBy() == nullptr);
	h->friend_setEffectivelyDead(false);
}

TEST_CASE("combine horde: a leader joins H + 0x264 (no XP), a second one is refused; a ComboHorde horde accepts its target horde and the merge is a counted stop")
{
	CombineWorld w;
	Object *lh = w.unit("CombineLeaderHorde", 'A', 300, 300);
	Object *leader = w.unit("CombineLeader", 'A', 400, 300);
	Object *second = w.unit("CombineLeader", 'A', 400, 400);
	w.frames(2);
	REQUIRE(hc(lh)->leader() == INVALID_ID);
	REQUIRE(rank(lh) == 1);
	const float xpBefore = lh->getExperienceTracker()->getExperience();
	const unsigned payloadBefore = hc(lh)->payloadCount();
	const unsigned long long rejoinedBefore = hc(lh)->exitStats().membersRejoined;
	CHECK(hc(lh)->canCombineWith(leader));
	hc(lh)->combine(leader, hc(lh)->firstMember(), false);
	CHECK(hc(lh)->leader() == leader->getID());
	CHECK(leader->getContainedBy() == lh);
	CHECK(rank(lh) == 1); // the leader branch RW 0x876394 gives no XP (unlike the banner branch's RW 0x876459)
	CHECK(lh->getExperienceTracker()->getExperience() == xpBefore);
	CHECK(hc(lh)->payloadCount() == payloadBefore); // RW 0x86C085: the leader is not payload
	CHECK(hc(lh)->exitStats().membersRejoined == rejoinedBefore); // a join is not a member coming back from a garrison
	CHECK(hc(lh)->core().slotOf(leader->getID()) == hc(lh)->core().leaderSlot()); // H + 0x268
	CHECK_FALSE(hc(lh)->canCombineWith(second)); // RW 0x86C826: the holder is set
	// the leader leaves (killed): RW 0x871915's H + 0x264 branch clears it
	leader->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	w.frames(2);
	CHECK(hc(lh)->leader() == INVALID_ID);
	CHECK(hc(lh)->canCombineWith(second));

	Object *combo = w.unit("CombineComboHorde", 'A', 300, 600);
	Object *target = w.unit("CombineHorde", 'A', 500, 600);
	Object *plain = w.unit("CombineLeaderHorde", 'A', 300, 800);
	w.frames(2);
	CHECK(hc(combo)->canCombineWith(target));       // RW 0x871EBB: a ComboHorde row targets CombineHorde
	CHECK_FALSE(hc(combo)->canCombineWith(plain));  // no row for CombineLeaderHorde
	CHECK_FALSE(hc(target)->canCombineWith(combo)); // the row is the asking horde's
	CHECK_FALSE(hc(combo)->canCombineWith(hc(combo)->firstMember())); // its own member (its horde is this one, RW 0x871E92)
	const unsigned mergesBefore = w.hits("[S-6006]");
	hc(combo)->combine(target, hc(combo)->firstMember(), false);
	CHECK(w.hits("[S-6006]") == mergesBefore + 1);
	CHECK(target->getContainedBy() == nullptr); // nothing happens (S-6006)
}

TEST_CASE("combine horde xfer: v2 round-trip, v1 UnportedBehaviorModule compatibility, and v3 rejection")
{
	CombineWorld w;
	Object *carrier = w.unit("CombineBannerman", 'A', 300, 300);
	CombineHordeSpecialPower *p = power(carrier);
	REQUIRE(p);
	p->setReadyFrame(456u);
	p->pauseCountdown(true);
	const unsigned readyBefore = p->getReadyFrame();
	REQUIRE(p->pauseCount() == 1);

	XferSave v2Save;
	p->xfer(v2Save);
	REQUIRE(!v2Save.data().empty());
	CHECK(v2Save.data().front() == 2);
	{
		XferLoad v2Load(v2Save.data());
		p->xfer(v2Load);
		CHECK(v2Load.atEnd());
		CHECK(p->getReadyFrame() == readyBefore);
		CHECK(p->pauseCount() == 1);
	}
	{
		std::vector<std::uint8_t> badVer = v2Save.data();
		badVer.front() = 3;
		XferLoad badLoad(badVer);
		CHECK_THROWS_AS(p->xfer(badLoad), XferException);
	}

	UnportedBehaviorModule legacy(carrier, nullptr, 256);
	XferSave v1Save;
	legacy.xfer(v1Save);
	REQUIRE(!v1Save.data().empty());
	CHECK(v1Save.data().front() == 1);
	XferLoad v1Load(v1Save.data());
	p->xfer(v1Load);
	CHECK(v1Load.atEnd());
	CHECK(p->getReadyFrame() == 0u);
	CHECK(p->pauseCount() == 0);
	CHECK(p->rechargeLength() == 0u);
	CHECK(p->triggers() == 0u);
}

TEST_CASE("combine horde: without a BannerCarrierPosition record the carrier does not join and S-6005 is not counted (RW 0x86D66D -> 0x876420)")
{
	CombineWorld w;
	Object *h = w.unit("CombineNoPositionHorde", 'A', 300, 300);
	Object *carrier = w.unit("CombineBannerman", 'A', 400, 300);
	w.frames(2);
	CHECK(hc(h)->canCombineWith(carrier)); // the slot check RW 0x86C81E passes
	const unsigned joinsBefore = w.hits("[S-6005]");
	hc(h)->combine(carrier, hc(h)->firstMember(), false);
	CHECK(carrier->getContainedBy() == nullptr);
	CHECK(hc(h)->bannerCarrier() == 0);
	CHECK(w.hits("[S-6005]") == joinsBefore);
}

TEST_CASE("combine horde: a joined carrier or leader lost on the way into a garrison keeps its slot off the free list and is cleared (RW 0x87370B -> 0x871915)")
{
	CombineWorld w;
	Object *h = w.unit("CombineFormationA", 'A', 300, 300);
	Object *carrier = w.unit("CombineBannerman", 'A', 400, 300);
	Object *leader = w.unit("CombineLeader", 'A', 400, 360);
	Object *house = w.unit("CombineLeader", 'A', 600, 600); // only its position is read (the garrison's)
	w.frames(2);
	HordeContain *c = hc(h);
	c->combine(carrier, c->firstMember(), false);
	c->combine(leader, c->firstMember(), false);
	REQUIRE(c->bannerCarrier() == carrier->getID());
	REQUIRE(c->core().bannerCarrierId() == carrier->getID());
	REQUIRE(c->leader() == leader->getID());
	const int bannerSlot = c->core().slotOf(carrier->getID());
	CHECK(bannerSlot == c->core().bannerSlot(0));
	REQUIRE(c->payloadCount() == 3u);
	const std::list<int> freeBefore = c->core().freeList();
	const unsigned long long freedBefore = c->exitStats().slotsFreedOnTheWay;

	// the carrier dies on its way: the entering pass (RW 0x876B25) forgets it
	c->releaseMemberForGarrison(carrier);
	carrier->friend_setEffectivelyDead(true);
	c->pushMembersIntoContainer(house);
	carrier->friend_setEffectivelyDead(false);
	CHECK(c->bannerCarrier() == 0);
	CHECK(c->core().bannerCarrierId() == INVALID_ID);
	CHECK(c->core().freeList() == freeBefore); // RW 0x86C4BE: the banner slot is no slot for a normal member
	CHECK(c->exitStats().slotsFreedOnTheWay == freedBefore);

	// the leader vanishes on its way: returnToFormation's pass (RW 0x8720C2) forgets it
	c->releaseMemberForGarrison(leader);
	const ObjectID leaderId = leader->getID();
	w.logic->destroyObject(leader);
	w.frames(1);
	REQUIRE(w.byId(leaderId) == nullptr);
	c->returnToFormation(false);
	CHECK(c->leader() == INVALID_ID); // RW 0x871934
	CHECK(c->core().freeList() == freeBefore);
	CHECK(c->payloadCount() == 3u); // three swordsmen: no stale leader taken off the count
	Object *next = w.unit("CombineLeader", 'A', 400, 420);
	CHECK(c->canCombineWith(next)); // RW 0x86C826: the holder is free again
}

TEST_CASE("combine horde: the formation swap hands the joined carrier over through combine with the flag (RW 0x8761A8); the leader joins the new formation as a "
		  "member (RW 0x876A08)")
{
	CombineWorld w;
	Object *h = w.unit("CombineFormationA", 'A', 300, 300);
	Object *carrier = w.unit("CombineBannerman", 'A', 400, 300);
	Object *leader = w.unit("CombineLeader", 'A', 400, 360);
	w.frames(2);
	hc(h)->combine(carrier, hc(h)->firstMember(), false);
	hc(h)->combine(leader, hc(h)->firstMember(), false);
	REQUIRE(hc(h)->bannerCarrier() == carrier->getID());
	REQUIRE(hc(h)->leader() == leader->getID());
	const unsigned count = hc(h)->getContainCount();
	REQUIRE(count == 5u);
	const unsigned joinsBefore = w.hits("[S-6005]");
	HordeContain *b = hc(h)->toggleFormation();
	REQUIRE(b != nullptr);
	REQUIRE(b == hc(h));
	CHECK_FALSE(b->hordeData().m_thisFormationIsTheMainFormation);
	CHECK(carrier->getContainedBy() == h);
	CHECK(b->bannerCarrier() == carrier->getID());
	CHECK(b->core().bannerCarrierId() == carrier->getID()); // RW 0x876394 through the hand-over
	CHECK(b->core().slotOf(carrier->getID()) == b->core().bannerSlot(0));
	CHECK(w.hits("[S-6005]") == joinsBefore + 1);
	// RW 0x875FB2 does not read the old H + 0x264: the leader is one of the listed members
	CHECK(leader->getContainedBy() == h);
	CHECK(b->leader() == INVALID_ID);
	CHECK(b->getContainCount() == count);
	CHECK(b->payloadCount() == 4u); // three swordsmen and the former leader; the carrier is not payload
}

namespace
{
// the edge distance offset (west of the horde) where CombatQueries' squared edge distance reaches 2500
float joinOffset(Object *carrier, Object *h)
{
	const Coord3D hp = *h->getPosition();
	float lo = 0.0f;
	float hi = 300.0f;
	for (int i = 0; i < 60; ++i)
	{
		const float mid = 0.5f * (lo + hi);
		const Coord3D cp{ hp.x - mid, hp.y, hp.z };
		if (CombatQueries::edgeDistanceSquared2D(*carrier, cp, *h, hp) < 2500.0f)
		{
			lo = mid;
		}
		else
		{
			hi = mid;
		}
	}
	return lo;
}

// a carrier placed `dx` west of the horde and `dz` below it uses the power: did it join at once (onEnter's internalUpdate, RW 0x751719)?
bool joinsAt(float dxFromBoundary, float dz)
{
	CombineWorld w;
	Object *h = w.unit("CombineHorde", 'A', 400, 400);
	Object *carrier = w.unit("CombineBannerman", 'A', 200, 400);
	w.frames(2);
	const float dx = joinOffset(carrier, h) + dxFromBoundary;
	const Coord3D hp = *h->getPosition();
	const Coord3D cp{ hp.x - dx, hp.y, carrier->getPosition()->z };
	carrier->setPosition(&cp);
	const Coord3D raised{ hp.x, hp.y, cp.z + dz };
	h->setPosition(&raised);
	power(carrier)->doSpecialPower(0);
	REQUIRE(state(carrier) == (unsigned)AI_COMBINE); // the order was taken; the state either joined or goes on
	return carrier->getContainedBy() == h;
}
} // namespace

TEST_CASE("combine horde: the join needs an edge distance squared below 2500 and a height difference below 10 (RW 0x747BB4 / 0x747BC5)")
{
	CHECK(joinsAt(-0.5f, 0.0f));
	CHECK_FALSE(joinsAt(0.5f, 0.0f)); // `2500 > d` is false
	CHECK(joinsAt(-0.5f, 9.99f));
	CHECK_FALSE(joinsAt(-0.5f, 10.0f)); // `10 > |dz|` is false at 10
	CHECK_FALSE(joinsAt(-0.5f, -10.0f));
}

TEST_CASE("combine horde: a carrier held off by the height difference joins once the heights match")
{
	CombineWorld w;
	Object *h = w.unit("CombineHorde", 'A', 400, 400);
	Object *carrier = w.unit("CombineBannerman", 'A', 200, 400);
	w.frames(2);
	const Coord3D hp = *h->getPosition();
	const Coord3D cp{ hp.x - (joinOffset(carrier, h) - 5.0f), hp.y, carrier->getPosition()->z };
	carrier->setPosition(&cp);
	const Coord3D raised{ hp.x, hp.y, cp.z + 12.0f };
	h->setPosition(&raised);
	power(carrier)->doSpecialPower(0);
	CHECK(carrier->getContainedBy() == nullptr);
	CHECK(state(carrier) == (unsigned)AI_COMBINE);
	const Coord3D level{ hp.x, hp.y, cp.z };
	h->setPosition(&level);
	w.frames(1);
	CHECK(carrier->getContainedBy() == h);
}
