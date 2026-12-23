// OpenBFME unit tests. GPL-3.0.
// AIFair (Commander v2): the AI knows what a human in its seat is shown: the fog, scouted buildings, stealth (also while the stealthed unit fires, which the engine
// shows to computer players), and nothing of what stands inside a building.

#include "doctest.h"

#include "CombatTestUtil.h"
#include "StealthArena.h"

#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/SkirmishAI/AIFair.h"
#include "GameLogic/System/InvisibilityManager.h"
#include "GameLogic/System/ShroudManager.h"

#include <string>
#include <vector>

using AIFair::Knowledge;

namespace
{
const char kFairObjects[] =
	"Object FairMan\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 8\n"
	"  GeometryMinorRadius = 8\n"
	"  GeometryHeight = 20\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"End\n"
	"Object FairFarm\n"
	"  KindOf = STRUCTURE IMMOBILE SELECTABLE\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 20\n"
	"  GeometryMinorRadius = 20\n"
	"  GeometryHeight = 20\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 1000\n"
	"  End\n"
	"End\n";

struct FairWorld : combattest::CombatWorld
{
	ShroudManager shroud;
	FairWorld() : CombatWorld(kFairObjects), shroud(*logic)
	{
		shroud.init(40.0f, 1);
		shroud.setExtent(0.0f, 0.0f, 1000.0f, 1000.0f);
		shroud.attach();
		shroud.revealMapForPlayer(viewer().getPlayerIndex()); // explored, in the fog, as a skirmish starts
	}
	Player &viewer() { return *playerOf('A'); }
	Knowledge known(const Object *o) { return AIFair::knowledgeOf(*logic, viewer(), *o); }
	// Alice looks at the 100 around (x, y), or stops looking
	void look(float x, float y, bool on)
	{
		shroud.revealCircle(x, y, 100.0f, 1u << viewer().getPlayerIndex(), on);
		frames(3);
	}
};
} // namespace

TEST_CASE("ai fair: an enemy unit is known only while it is seen, an enemy building stays known once seen")
{
	FairWorld w;
	Object *unit = w.unit("FairMan", 'B', 600, 600);
	Object *farm = w.unit("FairFarm", 'B', 640, 600);
	Object *far = w.unit("FairFarm", 'B', 200, 200);
	Object *own = w.unit("FairMan", 'A', 800, 200);
	CHECK(w.known(unit) == Knowledge::Hidden);
	CHECK(w.known(farm) == Knowledge::Hidden); // there since the start of the game: still not known before it is seen
	CHECK(w.known(own) == Knowledge::Visible);
	CHECK_FALSE(AIFair::isCellClear(*w.logic, w.viewer(), 600, 600));

	w.look(620, 600, true);
	CHECK(w.known(unit) == Knowledge::Visible);
	CHECK(w.known(farm) == Knowledge::Visible);
	CHECK(w.known(far) == Knowledge::Hidden);
	CHECK(AIFair::isCellClear(*w.logic, w.viewer(), 600, 600));

	w.look(620, 600, false);
	CHECK(w.known(unit) == Knowledge::Hidden);
	CHECK(w.known(farm) == Knowledge::Remembered);
	CHECK_FALSE(AIFair::isVisibleTo(*w.logic, w.viewer(), *farm)); // its health in the fog is not the AI's to read

	const std::uint32_t before = w.hash();
	w.known(unit);
	w.known(farm);
	CHECK(w.hash() == before);

	unit->kill(DAMAGE_UNRESISTABLE, 0);
	w.look(620, 600, true);
	CHECK(w.known(unit) == Knowledge::Hidden);
}

TEST_CASE("ai fair: a drawable the client hides and a unit out of the world are not known, in sight or not")
{
	FairWorld w;
	Object *unit = w.unit("FairMan", 'B', 600, 600);
	w.look(600, 600, true);
	REQUIRE(w.known(unit) == Knowledge::Visible);
	unit->setDrawableHidden(true);
	CHECK(w.known(unit) == Knowledge::Hidden);
	unit->setDrawableHidden(false);
	CHECK(w.known(unit) == Knowledge::Visible);
}

TEST_CASE("ai fair retail: a stealthed unit stays unknown to a computer player while it fires, although the engine's own test reveals it to one")
{
	if (!hudtest::haveWorld("ai fair: stealth"))
	{
		return;
	}
	stealthtest::Arena a(hudtest::shared());
	const unsigned stealthed = (unsigned)CombatNames::status("STEALTHED");
	Object *archers = a.place("GondorArcherHorde", 0, 600.0f, 600.0f);
	a.place("MordorFighterHorde", 1, 750.0f, 600.0f);
	const Player &computer = *a.player(1);
	REQUIRE(computer.getPlayerType() == PLAYER_COMPUTER);
	CHECK(AIFair::knowledgeOf(a.logic, computer, *archers) == Knowledge::Visible); // no shroud in this arena
	int revealedByEngine = 0, knownToAI = 0;
	for (int f = 0; f < 60; ++f)
	{
		a.run(1);
		for (Object *m : stealthtest::membersOf(*archers))
		{
			m->setStatus(stealthed, true);
			if (!m->isEffectivelyDead() && InvisibilityManager::isFiring(*m))
			{
				revealedByEngine += InvisibilityManager::isStealthedAndUndetected(*m, &computer) ? 0 : 1;
				knownToAI += AIFair::knowledgeOf(a.logic, computer, *m) == Knowledge::Hidden ? 0 : 1;
			}
		}
		knownToAI += AIFair::knowledgeOf(a.logic, computer, *archers) == Knowledge::Hidden ? 0 : 1;
	}
	MESSAGE("stealthed men seen firing by the engine's rule for computer players: " << revealedByEngine);
	CHECK(revealedByEngine > 0); // tolerance: how often they fire in 60 frames is the weapon's data; one is enough to tell the two rules apart
	CHECK(knownToAI == 0);
}

TEST_CASE("ai fair retail: the men of a horde that is hidden as a whole are not known, although each man alone is not stealthed; once detected they are")
{
	if (!hudtest::haveWorld("ai fair: a hidden horde"))
	{
		return;
	}
	stealthtest::Arena a(hudtest::shared());
	const unsigned stealthed = (unsigned)CombatNames::status("STEALTHED"), detected = (unsigned)CombatNames::status("DETECTED");
	Object *archers = a.place("GondorArcherHorde", 0, 600.0f, 600.0f);
	a.run(2);
	const Player &enemy = *a.player(1);
	const auto known = [&] {
		int n = 0;
		for (Object *m : stealthtest::membersOf(*archers))
		{
			n += AIFair::knowledgeOf(a.logic, enemy, *m) == Knowledge::Hidden ? 0 : 1;
		}
		return n;
	};
	const int men = (int)stealthtest::membersOf(*archers).size();
	REQUIRE(men == 15);
	CHECK(known() == men);
	archers->setStatus(stealthed, true); // the client hides the men with their horde's drawable (RW 0x673114)
	CHECK_FALSE(InvisibilityManager::isStealthedAndUndetected(*stealthtest::membersOf(*archers)[0], nullptr));
	CHECK(known() == 0);
	CHECK(AIFair::knowledgeOf(a.logic, enemy, *archers) == Knowledge::Hidden);
	CHECK(AIFair::knowledgeOf(a.logic, *a.player(0), *archers) == Knowledge::Visible); // its owner
	archers->setStatus(detected, true);
	CHECK(known() == men);
}

TEST_CASE("ai fair retail: the enemy's men inside a keep or a mine shaft are not known, although the shroud answers CLEAR for them")
{
	if (!hudtest::haveWorld("ai fair: a garrison"))
	{
		return;
	}
	stealthtest::Arena a(hudtest::shared());
	ShroudManager shroud(a.logic);
	shroud.init(40.0f, 1);
	shroud.setExtent(0.0f, 0.0f, 1200.0f, 1200.0f);
	shroud.attach();
	const Player &enemy = *a.player(1);
	shroud.revealMapForPlayerPermanently(enemy.getPlayerIndex()); // the whole map in sight: only the walls hide anything
	struct Case
	{
		const char *building, *horde;
		float y;
	};
	for (const Case &c : { Case{ "GondorKeep", "GondorArcherHorde", 300.0f }, Case{ "WildMineShaft", "GoblinFighterHorde", 800.0f } })
	{
		CAPTURE(std::string(c.building));
		Object *building = a.place(c.building, 0, 600.0f, c.y);
		building->friend_onBuildComplete();
		Object *horde = a.place(c.horde, 0, 400.0f, c.y);
		a.run(20);
		CHECK(AIFair::knowledgeOf(a.logic, enemy, *horde) == Knowledge::Visible);
		HordeContainInterface *h = horde->getContain()->getHordeContainInterface();
		h->enterContainer(building, CMD_FROM_PLAYER);
		bool inside = false;
		for (int f = 0; f < 600 && !inside; ++f)
		{
			a.run(1);
			inside = horde->getContainedBy() == building && h->allMembersEntered();
		}
		REQUIRE(inside);
		a.run(5);
		const std::vector<Object *> men = stealthtest::membersOf(*horde);
		REQUIRE_FALSE(men.empty());
		int clearForTheShroud = 0, known = 0;
		for (Object *m : men)
		{
			clearForTheShroud += shroud.clientObjectStatus(*m, enemy.getPlayerIndex()) == OBJECTSHROUD_CLEAR ? 1 : 0;
			known += AIFair::knowledgeOf(a.logic, enemy, *m) == Knowledge::Hidden ? 0 : 1;
		}
		CHECK(clearForTheShroud == (int)men.size());
		CHECK(known == 0);
		CHECK(AIFair::knowledgeOf(a.logic, enemy, *horde) == Knowledge::Hidden);
		CHECK(AIFair::knowledgeOf(a.logic, enemy, *building) == Knowledge::Visible);
	}
	a.logic.reset();
	shroud.detach();
}
