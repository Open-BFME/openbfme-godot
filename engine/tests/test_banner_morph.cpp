// OpenBFME. A banner carrier takes its look as it joins the horde (RW 0x870409 / 0x87643F -> 0x86BF96 -> 0x89A5C5), not in its first update, which comes only
// after IdleSpawnRate: until then a ranger horde's carrier was drawn as a soldier. Synthetic data; the retail cases are in test_hud_horde2_retail.cpp.
#include "doctest.h"
#include "CombatTestUtil.h"
#include "Horde2TestUtil.h"

#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Module/AIUpdate.h"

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
	// the update (RW 0x89ACE4) does not morph again
	w.frames(25);
	CHECK(has(*carrier, "USER_2"));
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
