// OpenBFME unit tests. GPL-3.0.
// The man a horde gets back from its banner carrier, a healer or a well (HordeContain::spawnReplacementMember, RW 0x873AE3): which man it is, the slot he takes, and
// what the horde hands him.
#include "doctest.h"
#include "CombatTestUtil.h"
#include "Horde2TestUtil.h"
#include "HudTestUtil.h"
#include "StealthArena.h"

#include "Common/Player.h"
#include "Common/ScoreKeeper.h"
#include "Common/Upgrade.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/HeroAbilityModules.h"
#include "GameLogic/Object/Contain/HordeContainBehaviorData.h"
#include "GameLogic/Object/Contain/HordeContainCore.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/ExperienceTracker.h"

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

namespace
{
std::string man(const std::string &name)
{
	return "Object " + name + "\n KindOf = INFANTRY SELECTABLE CAN_ATTACK SCORE\n TransportSlotCount = 1\n"
		" Geometry = CYLINDER\n GeometryMajorRadius = 8\n GeometryMinorRadius = 8\n GeometryHeight = 20\n"
		" WeaponSet\n  Conditions = None\n  Weapon = PRIMARY SwordWeapon\n End\n"
		" Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n Behavior = AIUpdateInterface AiTag\n End\n Behavior = DestroyDie DieTag\n End\n"
		" Behavior = WeaponSetUpgrade BladeTag\n  TriggeredBy = Upgrade_Barracks2\n End\n"
		" Behavior = TemporarilyDefectUpdate DefectTag\n  DefectDuration = 60000\n End\n"
		" LocomotorSet\n  Locomotor = WalkerLoco\n  Condition = SET_NORMAL\n  Speed = 40\n End\nEnd\n";
}

// two spearmen in front, two swordsmen behind them: a man never moves up into another kind's place
const std::string kObjects = man("Spearman") + man("Blademan") + man("Flagman") +
	"Object Ram\n KindOf = MACHINE SELECTABLE\n Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n Behavior = DestroyDie DieTag\n End\nEnd\n"
	"Object MixedHorde\n KindOf = HORDE MELEE_HORDE SELECTABLE CAN_ATTACK\n TransportSlotCount = 1\n"
	" Geometry = BOX\n GeometryMajorRadius = 30\n GeometryMinorRadius = 45\n GeometryHeight = 20\n"
	" Body = ImmortalBody BodyTag\n  MaxHealth = 1\n End\n Behavior = HordeAIUpdate AiTag\n End\n"
	" Behavior = HordeContain ContainTag\n  RankInfo = RankNumber:1 UnitType:Spearman Position:X:50 Y:0 Position:X:50 Y:20\n"
	"  RankInfo = RankNumber:2 UnitType:Blademan Position:X:30 Y:0 Position:X:30 Y:20\n  RanksThatStopAdvance = 1 2\n"
	"  BannerCarriersAllowed = Flagman\n  BannerCarrierPosition = UnitType:Spearman Pos:X:10 Y:10\n  Slots = 4\n  InitialPayload = Spearman 2\n  InitialPayload = Blademan 2\n End\n"
	" Behavior = TemporarilyDefectUpdate DefectTag\n  DefectDuration = 60000\n End\n"
	" LocomotorSet\n  Locomotor = HordeLoco\n  Condition = SET_NORMAL\n  Speed = 50\n End\nEnd\n"
	"Object Ship\n KindOf = VEHICLE SELECTABLE\n Body = ActiveBody BodyTag\n  MaxHealth = 500\n End\n"
	" Behavior = HordeTransportContain ContainTag\n  Slots = 10\n End\nEnd\n"
	"Object PlainCart\n KindOf = VEHICLE SELECTABLE\n Body = ActiveBody BodyTag\n  MaxHealth = 500\n End\n"
	" Behavior = TransportContain ContainTag\n  Slots = 10\n End\nEnd\n"
	"Object Tower\n KindOf = STRUCTURE SELECTABLE IMMOBILE\n Geometry = BOX\n GeometryMajorRadius = 20\n GeometryMinorRadius = 20\n GeometryHeight = 40\n"
	" Body = ActiveBody BodyTag\n  MaxHealth = 500\n End\n Behavior = HordeGarrisonContain ContainTag\n  ContainMax = 10\n End\nEnd\n"
	"Object PlainHouse\n KindOf = STRUCTURE SELECTABLE IMMOBILE\n Geometry = BOX\n GeometryMajorRadius = 20\n GeometryMinorRadius = 20\n GeometryHeight = 40\n"
	" Body = ActiveBody BodyTag\n  MaxHealth = 500\n End\n Behavior = GarrisonContain ContainTag\n  ContainMax = 10\n End\nEnd\n"
	"Object PlainFlagman\n KindOf = INFANTRY SELECTABLE CAN_ATTACK SCORE\n TransportSlotCount = 1\n"
	" Geometry = CYLINDER\n GeometryMajorRadius = 8\n GeometryMinorRadius = 8\n GeometryHeight = 20\n"
	" Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n Behavior = AIUpdateInterface AiTag\n End\n Behavior = DestroyDie DieTag\n End\n"
	" Behavior = BannerCarrierUpdate BannerTag\n  IdleSpawnRate = 2000\n  MeleeFreeUnitSpawnTime = 4000\n  DiedRespawnTime = 2000\n  MeleeFreeBannerReSpawnTime = 4000\n End\n"
	" LocomotorSet\n  Locomotor = WalkerLoco\n  Condition = SET_NORMAL\n  Speed = 40\n End\nEnd\n"
	"Object NoPosBannerHorde\n KindOf = HORDE MELEE_HORDE SELECTABLE CAN_ATTACK\n TransportSlotCount = 1\n"
	" Geometry = BOX\n GeometryMajorRadius = 30\n GeometryMinorRadius = 45\n GeometryHeight = 20\n"
	" Body = ImmortalBody BodyTag\n  MaxHealth = 1\n End\n Behavior = HordeAIUpdate AiTag\n End\n"
	" Behavior = HordeContain ContainTag\n  RankInfo = RankNumber:1 UnitType:Spearman Position:X:50 Y:0 Position:X:50 Y:20\n"
	"  BannerCarriersAllowed = PlainFlagman\n  Slots = 2\n  InitialPayload = Spearman 2\n End\n"
	" LocomotorSet\n  Locomotor = HordeLoco\n  Condition = SET_NORMAL\n  Speed = 50\n End\nEnd\n"
	"Object PlainFlagHorde\n KindOf = HORDE MELEE_HORDE SELECTABLE CAN_ATTACK\n TransportSlotCount = 1\n"
	" Geometry = BOX\n GeometryMajorRadius = 30\n GeometryMinorRadius = 45\n GeometryHeight = 20\n"
	" Body = ImmortalBody BodyTag\n  MaxHealth = 1\n End\n Behavior = HordeAIUpdate AiTag\n End\n"
	" Behavior = HordeContain ContainTag\n  RankInfo = RankNumber:1 UnitType:Spearman Position:X:50 Y:0 Position:X:50 Y:20\n"
	"  BannerCarriersAllowed = PlainFlagman\n  BannerCarrierPosition = UnitType:Spearman Pos:X:10 Y:10\n  Slots = 2\n  InitialPayload = Spearman 2\n End\n"
	" Behavior = TemporarilyDefectUpdate DefectTag\n  DefectDuration = 60000\n End\n"
	" LocomotorSet\n  Locomotor = HordeLoco\n  Condition = SET_NORMAL\n  Speed = 50\n End\nEnd\n"
	"Object HordeTypedBanner\n KindOf = HORDE INFANTRY SELECTABLE\n Geometry = CYLINDER\n GeometryMajorRadius = 8\n GeometryMinorRadius = 8\n GeometryHeight = 20\n"
	" Body = ActiveBody BodyTag\n  MaxHealth = 100\n End\n Behavior = DestroyDie DieTag\n End\n"
	" Behavior = BannerCarrierUpdate BannerTag\n  IdleSpawnRate = 2000\n  MeleeFreeUnitSpawnTime = 4000\n  DiedRespawnTime = 2000\n  MeleeFreeBannerReSpawnTime = 4000\n End\nEnd\n"
	"Object HordeBannerHorde\n KindOf = HORDE MELEE_HORDE SELECTABLE CAN_ATTACK\n TransportSlotCount = 1\n"
	" Geometry = BOX\n GeometryMajorRadius = 30\n GeometryMinorRadius = 45\n GeometryHeight = 20\n"
	" Body = ImmortalBody BodyTag\n  MaxHealth = 1\n End\n Behavior = HordeAIUpdate AiTag\n End\n"
	" Behavior = HordeContain ContainTag\n  RankInfo = RankNumber:1 UnitType:Spearman Position:X:50 Y:0 Position:X:50 Y:20\n"
	"  BannerCarriersAllowed = HordeTypedBanner\n  BannerCarrierPosition = UnitType:Spearman Pos:X:10 Y:10\n  Slots = 2\n  InitialPayload = Spearman 2\n End\n"
	" LocomotorSet\n  Locomotor = HordeLoco\n  Condition = SET_NORMAL\n  Speed = 50\n End\nEnd\n";

struct ReplacementWorld : combattest::CombatWorld
{
	Object *horde;

	ReplacementWorld() : combattest::CombatWorld(kObjects.c_str()), horde(unit("MixedHorde", 'A', 300, 300)) { REQUIRE(membersOf(horde).size() == 4); }
	HordeContain &contain() { return *dynamic_cast<HordeContain *>(horde->getContain()); }
	Object *back() { return contain().spawnReplacementMember(*horde->getPosition(), horde->getOrientation()); }
	std::vector<int> freeSlots() { return contain().freeSlotIndices(); }
	Object *carrier()
	{
		ExperienceTrackerTestAccess::setRank(*horde->getExperienceTracker(), 2);
		contain().bannerCheck(true);
		return byId(contain().bannerCarrier());
	}
};

// every horde of the installed game, one after the other, fresh on the map
void eachRetailHorde(const std::function<void(stealthtest::Arena &, Object &, HordeContain &)> &visit)
{
	stealthtest::Arena a(hudtest::shared());
	for (const ThingTemplate *t : a.logic.things().templates())
	{
		const std::vector<ThingTemplate::Nugget> &modules = t->getFinalOverride()->behaviorModules().nuggets();
		if (std::none_of(modules.begin(), modules.end(), [](const ThingTemplate::Nugget &n) { return dynamic_cast<const HordeContainBehaviorData *>(n.data.get()); }))
		{
			continue;
		}
		Object *horde = a.place(t->getName().c_str(), 0, 600, 600);
		if (HordeContain *contain = dynamic_cast<HordeContain *>(horde->getContain()))
		{
			INFO(t->getName());
			visit(a, *horde, *contain);
		}
		a.logic.destroyObject(horde);
		a.run(1);
	}
}

// the horde's first man dies and another one comes; null when the horde has no men or none can come
Object *replaceFirst(Object &horde, HordeContain &contain)
{
	const std::vector<Object *> men = stealthtest::membersOf(horde);
	if (men.empty())
	{
		return nullptr;
	}
	men[0]->kill(DAMAGE_UNRESISTABLE, 0);
	return horde.isDestroyed() ? nullptr : contain.spawnReplacementMember(*horde.getPosition(), horde.getOrientation());
}

int rankOf(const Object &o)
{
	return o.getExperienceTracker()->getRank();
}
} // namespace

TEST_CASE("replacement men: the man a horde gets back has the horde's upgrades")
{
	ReplacementWorld w;
	const UpgradeTemplate *blades = TheUpgradeCenter->findUpgrade("Upgrade_Barracks2"), *other = TheUpgradeCenter->findUpgrade("Upgrade_X");
	REQUIRE(blades);
	REQUIRE(other);
	w.horde->giveUpgrade(blades);
	w.horde->giveUpgrade(other);
	std::vector<Object *> men = w.membersOf(w.horde);
	men[0]->kill(DAMAGE_UNRESISTABLE, 0);
	men[0] = w.back();
	REQUIRE(men[0]);
	for (const Object *m : men)
	{
		CHECK(m->hasUpgrade(blades));
		CHECK_FALSE(m->hasUpgrade(other)); // no module of a man asks for it (RW 0x694914)
	}
}

TEST_CASE("replacement men: a dead man's place is the first free one, and the man who comes back is of the kind a place drawn at random is for")
{
	std::vector<std::string> kinds;
	for (unsigned seed = 100000000; seed <= 1200000000; seed += 100000000)
	{
		CAPTURE(seed);
		ReplacementWorld w;
		const std::vector<Object *> men = w.membersOf(w.horde); // two spearmen, two swordsmen: the places 0 .. 3
		REQUIRE(w.freeSlots().empty());
		CHECK(w.back() == nullptr);
		men[1]->kill(DAMAGE_UNRESISTABLE, 0);
		men[2]->kill(DAMAGE_UNRESISTABLE, 0);
		REQUIRE(w.freeSlots() == std::vector<int>{ 2, 1 }); // RW 0x86DC96: at the front of the list
		GameLogicRandom &random = w.logic->random();
		random.seedRandom(seed);
		GameLogicRandom same(random.algorithm());
		same.seedRandom(seed);
		const bool spearman = same.getValue(0, 1, "", 0) == 1;
		random.enableCallLog(true);
		const Object *back = w.back();
		REQUIRE(back);
		REQUIRE(!random.callLog().empty());
		CHECK(random.callLog()[0].line == 0x4A7);
		CHECK(back->getTemplate()->getName() == (spearman ? "Spearman" : "Blademan"));
		CHECK(w.contain().getMemberSlot(back) == (spearman ? 1 : 2));
		CHECK(w.freeSlots() == std::vector<int>{ spearman ? 2 : 1 });
		kinds.push_back(back->getTemplate()->getName());
	}
	CHECK(std::count(kinds.begin(), kinds.end(), "Spearman") == 8); // of 12 seeds
}

TEST_CASE("replacement men: the man a temporarily defected horde gets back goes home with it")
{
	ReplacementWorld w;
	Object *other = w.unit("Spearman", 'B', 600, 300);
	Team *const home = w.horde->getTeam();
	w.horde->defect(other, false);
	REQUIRE(w.horde->getTeam() == other->getTeam());
	w.membersOf(w.horde)[0]->kill(DAMAGE_UNRESISTABLE, 0);
	Object *back = w.back();
	REQUIRE(back);
	CHECK(back->getTeam() == other->getTeam());
	CHECK(back->getOriginalTeam() == home);
	const TemporarilyDefectUpdate &his = *TemporarilyDefectUpdate::of(*back), &theirs = *TemporarilyDefectUpdate::of(*w.horde);
	CHECK(his.dominator() == other->getID());
	CHECK(his.endFrame() == theirs.endFrame());
	w.horde->endDefection();
	CHECK(w.horde->getTeam() == home);
	CHECK(back->getTeam() == home);
}

TEST_CASE("replacement men: a horde inside a horde transport or horde garrison gets its man back held and clears held on exit")
{
	for (const char *containerTemplate : { "Ship", "Tower" })
	{
		CAPTURE(containerTemplate);
		ReplacementWorld w;
		Object *container = w.unit(containerTemplate, 'A', 300, 500);
		REQUIRE(container->getContain()->addToContain(w.horde));
		w.membersOf(w.horde)[0]->kill(DAMAGE_UNRESISTABLE, 0);
		Object *back = w.back();
		REQUIRE(back);
		CHECK(back->isDisabledByType(3)); // DISABLED_HELD: the horde container took him in (RW 0x86CC84)
		container->getContain()->exitObjectViaDoor(w.horde, 0);
		CHECK_FALSE(back->isDisabledByType(3)); // exit walks the horde's members and runs onRemoving
	}
}

TEST_CASE("replacement men: a plain transport or garrison does not leave a replacement man stuck DISABLED_HELD after exit")
{
	for (const char *containerTemplate : { "PlainCart", "PlainHouse" })
	{
		CAPTURE(containerTemplate);
		ReplacementWorld w;
		Object *container = w.unit(containerTemplate, 'A', 300, 500);
		REQUIRE(container->getContain()->addToContain(w.horde));
		for (Object *m : w.membersOf(w.horde))
		{
			REQUIRE_FALSE(m->isDisabledByType(3));
		}
		w.membersOf(w.horde)[0]->kill(DAMAGE_UNRESISTABLE, 0);
		Object *back = w.back();
		REQUIRE(back);
		CHECK_FALSE(back->isDisabledByType(3));
		container->getContain()->exitObjectViaDoor(w.horde, 0);
		CHECK_FALSE(back->isDisabledByType(3));
	}
}

TEST_CASE("replacement men: a man on his way into or out of a garrison is still one of the horde's")
{
	ReplacementWorld w;
	const UpgradeTemplate *blades = TheUpgradeCenter->findUpgrade("Upgrade_Barracks2"), *other = TheUpgradeCenter->findUpgrade("Upgrade_X");
	REQUIRE(blades);
	REQUIRE(other);
	Object *away = w.membersOf(w.horde)[0];
	w.contain().releaseMemberForGarrison(away);
	REQUIRE(w.membersOf(w.horde).size() == 3);
	w.horde->giveUpgrade(blades);
	CHECK(away->hasUpgrade(blades));
	away->giveUpgradeSelf(other);
	CHECK(w.horde->hasUpgrade(other));
	away->removeUpgrade(other);
	CHECK_FALSE(w.horde->hasUpgrade(other));

	w.horde->giveUpgradeSelf(other);
	w.contain().acceptMemberFromGarrison(away);
	CHECK(w.membersOf(w.horde).size() == 4);
	CHECK_FALSE(away->hasUpgrade(other)); // no module of his asks for it (RW 0x694914)
}

TEST_CASE("replacement men: a banner carrier has a place of his own and what the horde hands every new man")
{
	ReplacementWorld w;
	Object *other = w.unit("Spearman", 'B', 600, 300);
	Team *const home = w.horde->getTeam();
	w.horde->setWeaponSetFlag(0x19, true);
	w.horde->defect(other, false);
	Object *ship = w.unit("Ship", 'B', 300, 500);
	REQUIRE(ship->getContain()->addToContain(w.horde));
	Object *carrier = w.carrier();
	REQUIRE(carrier);
	CHECK(carrier->getContainedBy() == w.horde);
	CHECK(w.contain().getMemberSlot(carrier) == 4); // behind the four soldiers' places
	CHECK(((carrier->getWeaponSetFlags()[0] >> 0x19) & 1u) == 1u);
	CHECK(carrier->isDisabledByType(3)); // DISABLED_HELD: in the ship with the horde (RW 0x86CC84)
	CHECK(carrier->getTeam() == other->getTeam());
	ship->getContain()->exitObjectViaDoor(w.horde, 0);
	CHECK_FALSE(carrier->isDisabledByType(3)); // exit clears DISABLED_HELD on the banner carrier too
	w.horde->endDefection();
	CHECK(carrier->getTeam() == home);
	carrier->kill(DAMAGE_UNRESISTABLE, 0);
	CHECK(w.contain().bannerCarrier() == INVALID_ID);
	CHECK(w.freeSlots().empty());
}

TEST_CASE("replacement men: bannerCheck avoids per-frame churn, orphans, and false countdowns when combine cannot join")
{
	ReplacementWorld w;
	const auto countByName = [&](const char *name) {
		size_t n = 0;
		for (const Object *o = w.logic->getFirstObject(); o; o = o->getNextObject())
		{
			if (!o->isDestroyed() && o->getTemplate()->getName() == name)
			{
				++n;
			}
		}
		return n;
	};

	// Case 1: BannerCarriersAllowed without BannerCarrierPosition (RW 0x86D66D -> 0x876420):
	// preflight skips creation with zero ObjectID churn across frames
	Object *noPos = w.unit("NoPosBannerHorde", 'A', 400, 300);
	HordeContain &noPosContain = *dynamic_cast<HordeContain *>(noPos->getContain());
	ExperienceTrackerTestAccess::setRank(*noPos->getExperienceTracker(), 2);
	const size_t errorsBeforeNoPos = w.logic->report().errors.size();
	const ObjectID idBeforeNoPos = w.unit("Spearman", 'A', 100, 100)->getID();
	noPosContain.bannerCheck(true);
	w.frames(5);
	CHECK(noPosContain.bannerCarrier() == INVALID_ID);
	CHECK(countByName("PlainFlagman") == 0u);
	CHECK(w.unit("Spearman", 'A', 120, 100)->getID() == idBeforeNoPos + 1u); // zero carriers allocated over 5 update frames
	CHECK(w.logic->report().errors.size() == errorsBeforeNoPos + 1u);

	// Case 2: defected horde whose carrier template has no TemporarilyDefectUpdate (RW 0x86C854):
	// preflight skips creation with zero ObjectID churn while defected, and ending defection spawns immediately
	Object *plainHorde = w.unit("PlainFlagHorde", 'A', 500, 300);
	Object *enemy = w.unit("Spearman", 'B', 700, 300);
	HordeContain &plainContain = *dynamic_cast<HordeContain *>(plainHorde->getContain());
	ExperienceTrackerTestAccess::setRank(*plainHorde->getExperienceTracker(), 2);
	plainHorde->defect(enemy, false);
	const size_t errorsBeforeDefected = w.logic->report().errors.size();
	const ObjectID idBeforeDefected = w.unit("Spearman", 'A', 140, 100)->getID();
	plainContain.bannerCheck(true);
	w.frames(5);
	CHECK(plainContain.bannerCarrier() == INVALID_ID);
	CHECK(countByName("PlainFlagman") == 0u);
	CHECK(w.unit("Spearman", 'A', 160, 100)->getID() == idBeforeDefected + 1u); // zero carriers allocated while defected
	CHECK(w.logic->report().errors.size() == errorsBeforeDefected + 1u);

	// Once defection ends, the unarmed countdown allows immediate banner creation
	plainHorde->endDefection();
	plainContain.bannerCheck(true);
	Object *joined = w.byId(plainContain.bannerCarrier());
	REQUIRE(joined);
	CHECK(joined->getContainedBy() == plainHorde);
	CHECK(countByName("PlainFlagman") == 1u);

	// Case 3: combine() declines after creation (BannerCarriersAllowed names a HORDE template):
	// carrier is destroyed (no orphan) and a retry countdown prevents per-frame create/destroy churn
	Object *hordeBannerHorde = w.unit("HordeBannerHorde", 'A', 600, 300);
	HordeContain &hordeBannerContain = *dynamic_cast<HordeContain *>(hordeBannerHorde->getContain());
	ExperienceTrackerTestAccess::setRank(*hordeBannerHorde->getExperienceTracker(), 2);
	const size_t errorsBeforeDecline = w.logic->report().errors.size();
	const ObjectID idBeforeDecline = w.unit("Spearman", 'A', 180, 100)->getID();
	hordeBannerContain.bannerCheck(true);
	w.frames(5);
	CHECK(hordeBannerContain.bannerCarrier() == INVALID_ID);
	CHECK(countByName("HordeTypedBanner") == 0u);
	// Exactly 1 carrier was created+destroyed on the initial check; the armed retry countdown suppressed all 5 update frames
	CHECK(w.unit("Spearman", 'A', 200, 100)->getID() == idBeforeDecline + 2u);
	CHECK(w.logic->report().errors.size() == errorsBeforeDecline + 1u);
}

TEST_CASE("replacement men: a machine that leaves its horde leaves no place behind (RW 0x86C4D8)")
{
	ReplacementWorld w;
	Object *ram = w.unit("Ram", 'A', 400, 300);
	w.contain().addToContain(ram);
	REQUIRE(ram->getContainedBy() == w.horde);
	ram->kill(DAMAGE_UNRESISTABLE, 0);
	CHECK(w.membersOf(w.horde).size() == 4);
	CHECK(w.freeSlots().empty());
}

TEST_CASE("replacement men retail: whatever a horde's men were given, the man it gets back has it too")
{
	if (!hudtest::haveWorld("replacement men"))
	{
		return;
	}
	size_t hordes = 0, upgrades = 0;
	eachRetailHorde([&](stealthtest::Arena &, Object &horde, HordeContain &contain) {
		std::vector<const UpgradeTemplate *> all;
		for (unsigned bit = 0; bit < UpgradeMaskType::BITS; ++bit)
		{
			if (const UpgradeTemplate *u = TheUpgradeCenter->findUpgradeByMaskBit((int)bit))
			{
				all.push_back(u);
				horde.giveUpgradeSelf(u);
			}
		}
		contain.handDownUpgrades();
		const Object *back = replaceFirst(horde, contain);
		for (const Object *comrade : back ? stealthtest::membersOf(horde) : std::vector<Object *>{})
		{
			if (comrade == back || comrade->getTemplate() != back->getTemplate())
			{
				continue;
			}
			++hordes;
			std::vector<std::string> missing;
			for (const UpgradeTemplate *u : all)
			{
				upgrades += comrade->hasUpgrade(u) ? 1 : 0;
				if (comrade->hasUpgrade(u) != back->hasUpgrade(u))
				{
					missing.push_back(u->getUpgradeName());
				}
			}
			CHECK(missing == std::vector<std::string>{});
			break;
		}
	});
	CHECK(hordes == 158);
	CHECK(upgrades == 1549);
}

TEST_CASE("replacement men retail: the man a horde gets back has the horde's rank in RotWK, as far as his kind goes up")
{
	if (!hudtest::haveWorld("replacement men's rank"))
	{
		return;
	}
	for (const GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 })
	{
		const bool rotwk = edition == GameEdition::RotWK201; // RW 0x872D50; BFME2 1.06's 0x86FA46 has no such call
		size_t hordes = 0, veterans = 0;
		eachRetailHorde([&](stealthtest::Arena &a, Object &horde, HordeContain &contain) {
			a.logic.setEdition(edition);
			horde.getExperienceTracker()->gainLevels(2, false);
			if (const Object *back = replaceFirst(horde, contain))
			{
				Object *alone = a.place(back->getTemplate()->getName().c_str(), 0, 900, 900);
				alone->getExperienceTracker()->gainLevels(rotwk ? rankOf(horde) - rankOf(*alone) : 0, false);
				CHECK(rankOf(*back) == rankOf(*alone));
				++hordes;
				veterans += rankOf(*back) == 3 ? 1 : 0;
				a.logic.destroyObject(alone);
			}
		});
		CHECK(hordes == 161);
		CHECK(veterans == (rotwk ? 109 : 0));
	}
}

TEST_CASE("replacement men retail: a banner carrier has a place of his own, and nobody takes it for a soldier's when he dies")
{
	if (!hudtest::haveWorld("banner carrier places"))
	{
		return;
	}
	size_t carriers = 0, last = 0;
	std::string without, untrained;
	eachRetailHorde([&](stealthtest::Arena &a, Object &horde, HordeContain &contain) {
		const HordeContainModuleData &data = contain.hordeData();
		if (data.m_bannerCarriersAllowed.empty())
		{
			return;
		}
		horde.getExperienceTracker()->gainLevels(9, false);
		contain.bannerCheck(true);
		Object *carrier = a.logic.findObjectByID(contain.bannerCarrier());
		if (!carrier)
		{
			without += rankOf(horde) > (int)data.m_bannerCarrierMinLevel ? horde.getTemplate()->getName() + " " : "";
			return;
		}
		++carriers;
		int soldiers = 0;
		for (const RankInfo &rank : data.m_rankInfo)
		{
			soldiers += (int)rank.positions.size();
		}
		CHECK(contain.getMemberSlot(carrier) == soldiers + (data.m_leadersAllowed.empty() ? 0 : 1));
		untrained += rankOf(*carrier) != rankOf(horde) ? horde.getTemplate()->getName() : "";
		const std::vector<int> free = contain.freeSlotIndices();
		carrier->kill(DAMAGE_UNRESISTABLE, 0);
		if (data.m_bannerCarrierDestroyHordeOnDeath)
		{
			++last;
			CHECK(stealthtest::membersOf(horde).empty());
		}
		else
		{
			CHECK(contain.freeSlotIndices() == free);
		}
	});
	CHECK(carriers == 85);
	CHECK(last == 6);
	CHECK(without == "");
	CHECK(untrained == "ElvenRivendellArcherHorde"); // its carrier has no levels
}

TEST_CASE("replacement men retail: a banner carrier fights beside his men and is no trained unit in the score")
{
	if (!hudtest::haveWorld("a fighting banner carrier"))
	{
		return;
	}
	stealthtest::Arena a(hudtest::shared());
	Object *horde = a.place("GoblinFighterHorde", 0, 600, 600);
	Object *hero = a.place("GondorBoromir", 1, 800, 600);
	horde->getExperienceTracker()->gainLevels(1, false);
	HordeContain &contain = *dynamic_cast<HordeContain *>(horde->getContain());
	ScoreKeeper &score = horde->getControllingPlayer()->getScoreKeeper();
	score.setEnabled(true);
	score.setCounting(true);
	contain.bannerCheck(true);
	const ObjectID carrier = contain.bannerCarrier();
	REQUIRE(a.logic.findObjectByID(carrier));
	CHECK(score.unitsBuilt() == 0);
	CHECK(score.counting());
	a.place("GoblinFighter", 0, 600, 900);
	CHECK(score.unitsBuilt() == 1);
	bool struck = false;
	a.logic.combat().setDamageTrace([&](const Object &hit, std::uint32_t source, float, float taken) {
		struck = struck || (source == carrier && hit.getID() == hero->getID() && taken > 0.0f);
	});
	horde->getAIUpdateInterface()->aiAttackObject(hero, CMD_FROM_PLAYER);
	a.run(100);
	a.logic.combat().setDamageTrace(nullptr);
	CHECK(struck);
}
