// OpenBFME unit tests. GPL-3.0.
// AIKnowledge (Commander v2): what a commander remembers of the others is what it saw, and nothing that happens in the fog changes it.

#include "doctest.h"

#include "CombatTestUtil.h"

#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/Economy.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/SkirmishAI/AIKnowledge.h"
#include "GameLogic/System/ShroudManager.h"

#include <string>
#include <vector>

using Kind = AIKnowledge::Kind;
using State = AIKnowledge::State;

namespace
{
const char kKnowledgeObjects[] =
	"Object KnownMan\n"
	"  KindOf = INFANTRY SELECTABLE\n"
	"  Behavior = AIUpdateInterface ModuleTag_AI\n"
	"  End\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 8\n"
	"  GeometryMinorRadius = 8\n"
	"  GeometryHeight = 20\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 100\n"
	"  End\n"
	"End\n"
	"Object KnownFarm\n"
	"  KindOf = STRUCTURE IMMOBILE SELECTABLE\n"
	"  BuildCost = 300\n"
	"  Geometry = CYLINDER\n"
	"  GeometryMajorRadius = 20\n"
	"  GeometryMinorRadius = 20\n"
	"  GeometryHeight = 20\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 1000\n"
	"  End\n"
	"End\n";

struct KnowledgeWorld : combattest::CombatWorld
{
	ShroudManager shroud;
	AIKnowledge known;
	KnowledgeWorld() : CombatWorld(kKnowledgeObjects), shroud(*logic)
	{
		shroud.init(40.0f, 1);
		shroud.setExtent(0.0f, 0.0f, 1000.0f, 1000.0f);
		shroud.attach();
		shroud.revealMapForPlayer(viewer().getPlayerIndex()); // explored, in the fog, as a skirmish starts
	}
	Player &viewer() { return *playerOf('A'); }
	// Alice looks at the 100 around (x, y), or stops looking; then her commander looks at what she sees
	void look(float x, float y, bool on)
	{
		shroud.revealCircle(x, y, 100.0f, 1u << viewer().getPlayerIndex(), on);
		frames(3);
		known.update(*logic, viewer());
	}
	void wait(int n)
	{
		frames(n);
		known.update(*logic, viewer());
	}
	void wound(Object *o, float health) { dynamic_cast<ActiveBody &>(*o->getBodyModule()).friend_setHealthRaw(health); }
	void put(Object *o, float x, float y)
	{
		const Coord3D p{ x, y, 0.0f };
		o->setPosition(&p);
	}
	std::uint32_t hashOfKnown() const
	{
		StateHasher h;
		known.crc(h);
		return h.value();
	}
};
} // namespace

TEST_CASE("ai knowledge: a unit that leaves sight is lost where it was last seen, and nothing it does afterwards is known")
{
	KnowledgeWorld w;
	Object *man = w.unit("KnownMan", 'B', 600, 600);
	const ObjectID id = man->getID();
	w.wait(1);
	CHECK(w.known.find(id) == nullptr);

	w.look(600, 600, true);
	const AIKnowledge::Record *r = w.known.find(id);
	REQUIRE(r != nullptr);
	CHECK(r->state == State::Visible);
	CHECK(r->kind == Kind::Unit);
	CHECK(r->owner == w.playerOf('B')->getPlayerIndex());
	CHECK(r->men == 1);
	CHECK(r->permille == 1000);
	CHECK(r->position.x == 600.0f);
	CHECK(r->lastSeen == w.logic->getFrame());
	const std::uint32_t first = r->firstSeen, last = r->lastSeen;

	w.look(600, 600, false);
	r = w.known.find(id);
	REQUIRE(r != nullptr);
	CHECK(r->state == State::Lost);
	CHECK(r->lastSeen == last);
	CHECK_FALSE(r->placeEmpty);

	// it walks away and is wounded in the fog
	w.put(man, 200, 200);
	w.wound(man, 10.0f);
	w.wait(3);
	r = w.known.find(id);
	REQUIRE(r != nullptr);
	CHECK(r->state == State::Lost);
	CHECK(r->position.x == 600.0f);
	CHECK(r->permille == 1000);

	// the place is looked at: it is not there; where it is stays open
	w.look(600, 600, true);
	r = w.known.find(id);
	REQUIRE(r != nullptr);
	CHECK(r->state == State::Lost);
	CHECK(r->placeEmpty);

	w.look(200, 200, true);
	r = w.known.find(id);
	REQUIRE(r != nullptr);
	CHECK(r->state == State::Visible);
	CHECK(r->position.x == 200.0f);
	CHECK(r->permille == 100);
	CHECK(r->firstSeen == first);
	CHECK_FALSE(r->placeEmpty);
}

TEST_CASE("ai knowledge: a death in sight is seen, a death in the fog is not")
{
	KnowledgeWorld w;
	Object *seen = w.unit("KnownMan", 'B', 600, 600), *unseen = w.unit("KnownMan", 'B', 300, 300);
	const ObjectID seenId = seen->getID(), unseenId = unseen->getID();
	w.look(600, 600, true);
	w.look(300, 300, true);
	CHECK(w.known.records().size() == 2);
	w.look(300, 300, false);

	seen->kill(DAMAGE_UNRESISTABLE, 0);
	unseen->kill(DAMAGE_UNRESISTABLE, 0);
	w.wait(5);
	CHECK(w.known.find(seenId) == nullptr);
	const AIKnowledge::Record *r = w.known.find(unseenId);
	REQUIRE(r != nullptr);
	CHECK(r->state == State::Lost);
}

TEST_CASE("ai knowledge: a building in the fog is what was last seen of it, until somebody looks")
{
	KnowledgeWorld w;
	Object *farm = w.unit("KnownFarm", 'B', 600, 600);
	const ObjectID id = farm->getID();
	w.look(600, 600, true);
	const AIKnowledge::Record *r = w.known.find(id);
	REQUIRE(r != nullptr);
	CHECK(r->state == State::Visible);
	CHECK(r->kind == Kind::Structure);
	CHECK(r->milliValue == 300000);
	CHECK(r->hitPoints == 1000);
	CHECK(r->earning == 1000);

	w.look(600, 600, false);
	farm->getBodyModule()->setMaxHealth(1500.0f, 0);
	w.wound(farm, 200.0f);
	w.logic->economy().setAttributeModifierProvider([](const Object &, int type, float &out) { // a power falls on it
		out = type == Economy::ATTRIBUTE_MODIFIER_PRODUCTION ? 3.0f : 1.0f;
		return true;
	});
	w.wait(3);
	r = w.known.find(id);
	REQUIRE(r != nullptr);
	CHECK(r->state == State::Remembered);
	CHECK(r->permille == 1000); // its health in the fog is not known
	CHECK(r->hitPoints == 1000);
	CHECK(r->earning == 1000);

	w.look(600, 600, true);
	CHECK(w.known.find(id)->state == State::Visible);
	CHECK(w.known.find(id)->permille == 133);
	CHECK(w.known.find(id)->hitPoints == 1500);
	CHECK(w.known.find(id)->earning == 3000);

	// razed in the fog by somebody else
	w.look(600, 600, false);
	w.logic->destroyObject(farm);
	w.wait(5);
	CHECK(w.byId(id) == nullptr);
	r = w.known.find(id);
	REQUIRE(r != nullptr);
	CHECK(r->state == State::Remembered);
	CHECK(r->permille == 133);

	w.look(600, 600, true);
	CHECK(w.known.find(id) == nullptr);
}

TEST_CASE("ai knowledge: the player's own and allied things are not recorded, nor what became its own")
{
	KnowledgeWorld w;
	Object *own = w.unit("KnownMan", 'A', 600, 600);
	Object *farm = w.unit("KnownFarm", 'B', 640, 600);
	const ObjectID ownId = own->getID(), farmId = farm->getID();
	w.look(620, 600, true);
	CHECK(w.known.find(ownId) == nullptr);
	REQUIRE(w.known.find(farmId) != nullptr);
	farm->setTeam(w.teamA());
	w.wait(1);
	CHECK(w.known.records().empty());
}

TEST_CASE("ai knowledge: looking changes nothing in the world, and the memory saves and loads")
{
	KnowledgeWorld w;
	Object *man = w.unit("KnownMan", 'B', 600, 600);
	w.unit("KnownFarm", 'B', 640, 600);
	w.look(620, 600, true);
	w.look(620, 600, false);
	const std::uint32_t before = w.hash();
	w.known.update(*w.logic, w.viewer());
	CHECK(w.hash() == before);

	XferSave save;
	w.known.xfer(save, *w.logic);
	AIKnowledge loaded;
	XferLoad load(save.data());
	loaded.xfer(load, *w.logic);
	CHECK(loaded.records().size() == 2);
	StateHasher h;
	loaded.crc(h);
	CHECK(h.value() == w.hashOfKnown());
	CHECK(loaded.find(man->getID())->state == State::Lost);
}
