// OpenBFME. A banner carrier takes its look as it joins the horde (RW 0x870409 / 0x87643F -> 0x86BF96 -> 0x89A5C5), not in its first update, which comes only
// after IdleSpawnRate: until then a ranger horde's carrier was drawn as a soldier. Synthetic data; the retail cases are in test_hud_horde2_retail.cpp.
#include "doctest.h"
#include "CombatTestUtil.h"
#include "Horde2TestUtil.h"

#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Contain/HordeContainCore.h"

#include <set>

using namespace combattest;
using namespace horde2test;

namespace
{
HordeContain *hc(Object *h)
{
	return dynamic_cast<HordeContain *>(h->getContain());
}

void swap(std::string &s, const std::string &from, const std::string &to)
{
	const size_t at = s.find(from);
	REQUIRE(at != std::string::npos);
	s.replace(at, from.size(), to);
}

// kBannerObjects with `morphLines` in place of its MorphCondition line, a BannerMorphFX and a SET_MOUNTED locomotor set
std::string morphObjects(const std::string &morphLines)
{
	std::string s(kBannerObjects);
	swap(s, "    MorphCondition = UnitType:Swordsman ModelState:\"USER_2\"\n", morphLines + "    BannerMorphFX = FX_TestMorph\n");
	const std::string normal = "  LocomotorSet\n    Locomotor = WalkerLoco\n    Condition = SET_NORMAL\n    Speed = 55\n  End\n";
	swap(s, normal, normal + "  LocomotorSet\n    Locomotor = WalkerLoco\n    Condition = SET_MOUNTED\n    Speed = 80\n  End\n");
	return s;
}

bool has(const Object &o, const char *condition)
{
	return o.testModelCondition(CombatNames::modelCondition(condition));
}

unsigned long long morphFX(CombatWorld &w)
{
	const auto &per = w.logic->fxEvents().perSite();
	const auto it = per.find("BannerCarrierUpdate BannerMorphFX");
	return it == per.end() ? 0u : it->second;
}

// a BannerHorde whose carrier has just been made; the carrier's first update is still IdleSpawnRate (10 frames) away
Object *freshCarrier(CombatWorld &w, Object *h)
{
	w.combat().setAutoAcquireEnabled(false);
	w.frames(10);
	REQUIRE(hc(h)->bannerCarrier() == INVALID_ID);
	REQUIRE(morphFX(w) == 0u);
	ExperienceTrackerTestAccess::setRank(*h->getExperienceTracker(), 1);
	hc(h)->bannerCheck(true);
	Object *carrier = w.byId(hc(h)->bannerCarrier());
	REQUIRE(carrier != nullptr);
	REQUIRE(carrier->getContainedBy() == h);
	return carrier;
}
} // namespace

TEST_CASE("banner morph: a new carrier has its MorphCondition look, FX and locomotor set the moment it joins")
{
	const std::string objects = morphObjects("    MorphCondition = UnitType:Archer ModelState:\"USER_3\"\n"
											 "    MorphCondition = UnitType:Swordsman Locomotor:SET_MOUNTED ModelState:\"USER_2 MOUNTED\"\n");
	CombatWorld w(objects.c_str());
	Object *h = w.unit("BannerHorde", 'A', 300, 300);
	Object *carrier = freshCarrier(w, h);
	CHECK(has(*carrier, "USER_2"));
	CHECK(has(*carrier, "MOUNTED"));
	CHECK_FALSE(has(*carrier, "USER_1"));
	CHECK_FALSE(has(*carrier, "USER_3"));
	CHECK(carrier->getAIUpdateInterface()->curLocomotorSet() == LOCOMOTORSET_MOUNTED);
	REQUIRE(morphFX(w) == 1u);
	const FXEvent &fx = w.logic->fxEvents().frameEvents().back();
	CHECK(*fx.fxList == "FX_TestMorph");
	CHECK(fx.primary == carrier->getID());
	// the update (RW 0x89ACE4) does not morph again: a condition taken away stays away
	carrier->setModelConditionState(CombatNames::modelCondition("USER_2"), false);
	w.frames(25);
	CHECK_FALSE(has(*carrier, "USER_2"));
	CHECK(morphFX(w) == 1u);
}

TEST_CASE("banner morph: without a line for the unit type the carrier takes USER_1 and keeps its locomotor set (RW 0x89A53A)")
{
	CombatWorld w(morphObjects("    MorphCondition = UnitType:Archer Locomotor:SET_MOUNTED ModelState:\"USER_3\"\n").c_str());
	Object *h = w.unit("BannerHorde", 'A', 300, 300);
	Object *carrier = freshCarrier(w, h);
	CHECK(has(*carrier, "USER_1"));
	CHECK_FALSE(has(*carrier, "USER_3"));
	CHECK(carrier->getAIUpdateInterface()->curLocomotorSet() == LOCOMOTORSET_NORMAL);
	CHECK(morphFX(w) == 1u);
}

TEST_CASE("banner morph: the horde's own carrier holds the banner slot (RW 0x870409 -> 0x876394); its death frees no member's slot")
{
	CombatWorld w(morphObjects("    MorphCondition = UnitType:Swordsman ModelState:\"USER_2\"\n").c_str());
	Object *h = w.unit("BannerHorde", 'A', 300, 300);
	Object *carrier = freshCarrier(w, h);
	const HordeContainCore &core = hc(h)->core();
	CHECK(core.bannerCarrierId() == carrier->getID());
	CHECK(core.slotOf(carrier->getID()) == core.bannerSlot(0));
	REQUIRE(core.freeList().empty());
	std::set<int> slots;
	for (const Object *m : w.membersOf(h))
	{
		slots.insert(core.slotOf(m->getID()));
	}
	CHECK(slots == std::set<int>{ 0, 1, 2, core.bannerSlot(0) });
	carrier->kill(DAMAGE_UNRESISTABLE, 0);
	w.frames(2);
	REQUIRE(hc(h)->bannerCarrier() == INVALID_ID);
	CHECK(core.bannerCarrierId() == INVALID_ID);
	CHECK(core.freeList().empty()); // RW 0x86C4BE: the three swordsmen still stand on 0, 1 and 2
	slots.clear();
	for (const Object *m : w.membersOf(h))
	{
		slots.insert(core.slotOf(m->getID()));
	}
	CHECK(slots == std::set<int>{ 0, 1, 2 });
}

TEST_CASE("banner morph: a reform hands out the soldiers' slots only, the carrier keeps the banner's (RW 0x877ED7 -> 0x86C4BE)")
{
	CombatWorld w(morphObjects("    MorphCondition = UnitType:Swordsman ModelState:\"USER_2\"\n").c_str());
	Object *h = w.unit("BannerHorde", 'A', 300, 300);
	Object *carrier = freshCarrier(w, h);
	const HordeContainCore &core = hc(h)->core();
	const int banner = core.bannerSlot(0);
	HordeContainCore::Placement owner;
	owner.position = *h->getPosition();
	owner.angle = h->getOrientation();
	owner.computeTrig();
	// everybody on his slot but one swordsman, who stands beside the carrier: of all slots the banner's is the nearest to him
	Object *displaced = nullptr;
	for (Object *m : w.membersOf(h))
	{
		const int slot = core.slotOf(m->getID());
		Coord3D at = core.getSlotWorldPosByIndex(slot, owner);
		if (slot == 0)
		{
			displaced = m;
			at = core.getSlotWorldPosByIndex(banner, owner);
			at.x -= 3.0f;
		}
		m->setPosition(&at);
	}
	REQUIRE(displaced != nullptr);
	hc(h)->endReform();
	CHECK(core.slotOf(carrier->getID()) == banner);
	CHECK(core.slotOf(displaced->getID()) == 0);
	std::set<int> slots;
	for (const Object *m : w.membersOf(h))
	{
		slots.insert(core.slotOf(m->getID()));
	}
	CHECK(slots == std::set<int>{ 0, 1, 2, banner });
}

TEST_CASE("banner morph: a formation that makes its own carrier in the swap plays no BannerMorphFX either (RW 0x87613E, before the adoption RW 0x876B07)")
{
	std::string objects = morphObjects("    MorphCondition = UnitType:Swordsman ModelState:\"USER_2\"\n");
	const size_t at = objects.find("Object BannerHorde\n");
	REQUIRE(at != std::string::npos);
	std::string other = objects.substr(at);
	swap(objects, "    BannerCarrierMinLevel = 0\n", "    BannerCarrierMinLevel = 0\n    AlternateFormation = BannerHordeB\n    ThisFormationIsTheMainFormation = Yes\n");
	swap(other, "Object BannerHorde\n", "Object BannerHordeB\n");
	swap(other, "    BannerCarrierMinLevel = 0\n", "    BannerCarrierMinLevel = 0\n    AlternateFormation = BannerHorde\n    ThisFormationIsTheMainFormation = No\n");
	CombatWorld w((objects + other).c_str());
	Object *h = w.unit("BannerHorde", 'A', 300, 300);
	const ObjectID old = freshCarrier(w, h)->getID();
	REQUIRE(morphFX(w) == 1u);
	w.frames(30); // past the 4 seconds without a shot that bannerCheck asks for (RW 0x871A43)
	REQUIRE(hc(h)->bannerCarrier() == old);
	REQUIRE(hc(h)->toggleFormation() != nullptr);
	const Object *fresh = w.byId(hc(h)->bannerCarrier());
	REQUIRE(fresh != nullptr);
	CHECK(fresh->getID() != old);
	CHECK(has(*fresh, "USER_2"));
	CHECK(morphFX(w) == 1u);
}

TEST_CASE("banner morph: a carrier destroyed in the frame of the formation swap is not handed over (BannerCarrierDestroyHordeOnDeath keeps its id, RW 0x871957)")
{
	std::string objects = morphObjects("    MorphCondition = UnitType:Swordsman ModelState:\"USER_2\"\n");
	const size_t at = objects.find("Object BannerHorde\n");
	REQUIRE(at != std::string::npos);
	std::string other = objects.substr(at);
	const std::string destroy = "    BannerCarrierDestroyHordeOnDeath = Yes\n    BannerCarrierHordeDeathType = +NORMAL\n";
	swap(objects, "    BannerCarrierMinLevel = 0\n", "    BannerCarrierMinLevel = 0\n    AlternateFormation = BannerHordeB\n    ThisFormationIsTheMainFormation = Yes\n" + destroy);
	swap(other, "Object BannerHorde\n", "Object BannerHordeB\n");
	// MinLevel 5: the new formation makes no carrier of its own, so it would take the old one
	swap(other, "    BannerCarrierMinLevel = 0\n", "    BannerCarrierMinLevel = 5\n    AlternateFormation = BannerHorde\n    ThisFormationIsTheMainFormation = No\n" + destroy);
	// a member without a body outlives the carrier (RW 0x87198A) and keeps the horde
	other += "Object BannerGhost\n  KindOf = INFANTRY\n  Geometry = CYLINDER\n  GeometryMajorRadius = 8\n  GeometryMinorRadius = 8\n  GeometryHeight = 20\nEnd\n";
	CombatWorld w((objects + other).c_str());
	Object *h = w.unit("BannerHorde", 'A', 300, 300);
	Object *carrier = freshCarrier(w, h);
	const ObjectID id = carrier->getID();
	Object *ghost = w.unit("BannerGhost", 'A', 300, 300);
	REQUIRE(hc(h)->addToContain(ghost));
	w.logic->destroyObject(carrier);
	REQUIRE(w.byId(id) == carrier); // on the destroy list, not deleted yet
	REQUIRE(hc(h)->bannerCarrier() == id);
	REQUIRE_FALSE(h->isDestroyed());
	REQUIRE(hc(h)->toggleFormation() != nullptr);
	CHECK(hc(h)->bannerCarrier() == INVALID_ID);
	// before any frame runs: a destroyed member in the list would be freed memory after it
	bool listed = false;
	for (const Object *m : *hc(h)->getContainedItemsList())
	{
		listed = listed || m == carrier;
	}
	REQUIRE_FALSE(listed);
	w.frames(2);
	CHECK(w.byId(id) == nullptr);
	REQUIRE(w.byId(h->getID()) == h);
	CHECK(ghost->getContainedBy() == h);
}

TEST_CASE("banner morph: a carrier that joins another horde loses its old look; the formation swap hands it over without the FX (H + 0x2B4)")
{
	std::string objects = morphObjects("    MorphCondition = UnitType:Swordsman ModelState:\"USER_2 PASSENGER_VARIATION_3\"\n");
	// a second formation of the horde, each naming the other
	const size_t at = objects.find("Object BannerHorde\n");
	REQUIRE(at != std::string::npos);
	std::string other = objects.substr(at);
	swap(objects, "    BannerCarrierMinLevel = 0\n", "    BannerCarrierMinLevel = 0\n    AlternateFormation = BannerHordeB\n    ThisFormationIsTheMainFormation = Yes\n");
	swap(other, "Object BannerHorde\n", "Object BannerHordeB\n");
	// MinLevel 5: the new formation makes no carrier of its own, the old one is handed over
	swap(other, "    BannerCarrierMinLevel = 0\n", "    BannerCarrierMinLevel = 5\n    AlternateFormation = BannerHorde\n    ThisFormationIsTheMainFormation = No\n");
	CombatWorld w((objects + other).c_str());
	Object *h = w.unit("BannerHorde", 'A', 300, 300);
	w.combat().setAutoAcquireEnabled(false);
	Object *carrier = w.unit("Bannerman", 'A', 330, 300);
	w.frames(10);
	carrier->setModelConditionState(CombatNames::modelCondition("USER_7"), true);
	carrier->setModelConditionState(CombatNames::modelCondition("USER_75"), true);
	hc(h)->combine(carrier, hc(h)->firstMember(), false);
	REQUIRE(hc(h)->bannerCarrier() == carrier->getID());
	CHECK(has(*carrier, "USER_2"));
	CHECK(has(*carrier, "PASSENGER_VARIATION_3"));
	CHECK_FALSE(has(*carrier, "USER_7"));
	CHECK_FALSE(has(*carrier, "USER_75"));
	CHECK(morphFX(w) == 1u);

	carrier->setModelConditionState(CombatNames::modelCondition("USER_2"), false);
	REQUIRE(hc(h)->toggleFormation() != nullptr);
	REQUIRE(hc(h)->bannerCarrier() == carrier->getID());
	CHECK(has(*carrier, "USER_2")); // morphed again
	CHECK(morphFX(w) == 1u);        // and silently
}
