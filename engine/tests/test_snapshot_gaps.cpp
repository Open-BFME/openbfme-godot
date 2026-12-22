// OpenBFME unit tests. GPL-3.0.
//
// Two gaps of the native snapshot, found by playing random orders, saving at a random frame and playing the same frames again from the save: a horde that
// switched its formation, and the costs former searches leave in the pathfinder's cell records. A loaded game went
// another way than the game that was saved. SKIPs loudly without the installs.

#include "doctest.h"

#include "HudTestUtil.h"

#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/AI/AIPathfind.h"
#include "GameLogic/AI/AIWorld.h"
#include "GameLogic/AI/AIXfer.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/HordeContain.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"

#include <cstring>
#include <string>
#include <vector>

using namespace hudtest;

namespace
{
HordeContain *hordeOf(Rig &r, ObjectID id)
{
	Object *horde = r.logic().findObjectByID(id);
	REQUIRE(horde != nullptr);
	HordeContain *contain = dynamic_cast<HordeContain *>(horde->getContain());
	REQUIRE(contain != nullptr);
	return contain;
}

std::vector<std::uint32_t> hashesOf(Rig &r, int frames)
{
	std::vector<std::uint32_t> out;
	for (int i = 0; i < frames; ++i)
	{
		r.frame(1);
		out.push_back(r.logic().computeStateHash());
	}
	return out;
}
} // namespace

TEST_CASE("snapshot retail: a horde saved in its switched formation loads in that formation, goes on as the saved game did and switches back")
{
	if (!haveWorld("snapshot of a switched formation"))
	{
		return;
	}
	Rig r(shared());
	const auto worldContext = shared().world->enterContext();
	r.frame(3);
	const Coord3D at = r.freeSpot(600.0f, 600.0f, 80.0f);
	// retail 2.01: AlternateFormation = GondorTowerShieldGuardHordePorcupine, MinimumHordeSize 4 there
	const ObjectID id = r.make("GondorTowerShieldGuardHorde", at.x, at.y)->getID();
	r.frame(20);
	CHECK(hordeOf(r, id)->swappedFormation() == nullptr);
	std::string error;
	std::vector<std::uint8_t> before;
	REQUIRE_MESSAGE(r.logic().saveSnapshot(before, &error), error);
	REQUIRE(hordeOf(r, id)->toggleFormation() != nullptr);
	r.frame(20);
	HordeContain *switched = hordeOf(r, id);
	REQUIRE(switched->swappedFormation() != nullptr);
	CHECK(switched->swappedFormation()->getName() == "GondorTowerShieldGuardHordePorcupine");
	CHECK(switched->hordeData().m_isPorcupineFormation);

	std::vector<std::uint8_t> snapshot, again;
	REQUIRE_MESSAGE(r.logic().saveSnapshot(snapshot, &error), error);
	auto rest = [&r, id] {
		std::vector<std::uint32_t> hashes = hashesOf(r, 40);
		REQUIRE(hordeOf(r, id)->canToggleFormation());
		REQUIRE(hordeOf(r, id)->toggleFormation() != nullptr); // back to its own
		CHECK(hordeOf(r, id)->swappedFormation() == nullptr);
		CHECK_FALSE(hordeOf(r, id)->hordeData().m_isPorcupineFormation);
		for (std::uint32_t h : hashesOf(r, 40))
		{
			hashes.push_back(h);
		}
		return hashes;
	};
	const std::vector<std::uint32_t> played = rest();
	REQUIRE_MESSAGE(r.game->loadSnapshot(snapshot, &error), error);
	HordeContain *loaded = hordeOf(r, id);
	REQUIRE(loaded->swappedFormation() != nullptr);
	CHECK(loaded->swappedFormation()->getName() == "GondorTowerShieldGuardHordePorcupine");
	CHECK(loaded->hordeData().m_isPorcupineFormation);
	REQUIRE_MESSAGE(r.logic().saveSnapshot(again, &error), error);
	CHECK(again == snapshot);
	CHECK(rest() == played);
	// a save from before the switch loads over the switched horde: its own formation
	REQUIRE_MESSAGE(r.game->loadSnapshot(before, &error), error);
	CHECK(hordeOf(r, id)->swappedFormation() == nullptr);
	CHECK_FALSE(hordeOf(r, id)->hordeData().m_isPorcupineFormation);
}

TEST_CASE("snapshot retail: a formation that is none for the object is refused by name")
{
	if (!haveWorld("snapshot of a wrong formation"))
	{
		return;
	}
	Rig r(shared());
	const auto worldContext = shared().world->enterContext();
	r.frame(3);
	const Coord3D at = r.freeSpot(600.0f, 600.0f, 80.0f);
	Object *horde = r.make("GondorTowerShieldGuardHorde", at.x, at.y);
	r.frame(2);
	const ThingTemplate *single = r.logic().things().findTemplate("GondorTowerShieldGuard");
	REQUIRE(single != nullptr);
	auto refusal = [](Object &object, const ThingTemplate &of) -> std::string {
		try
		{
			HordeContain::loadFormation(object, of);
		}
		catch (const XferException &e)
		{
			return e.what();
		}
		return "";
	};
	CHECK(refusal(*horde, *single) == "the snapshot's object " + std::to_string(horde->getID()) +
		" 'GondorTowerShieldGuardHorde' is in the formation of 'GondorTowerShieldGuard', which is none for it");
	Object *member = hordeOf(r, horde->getID())->getContainedItemsList()->front();
	CHECK(refusal(*member, *horde->getTemplate()) == "the snapshot's object " + std::to_string(member->getID()) + " '" + member->getTemplate()->getName() +
		"' is in the formation of 'GondorTowerShieldGuardHorde', which is none for it");
}

TEST_CASE("snapshot retail: the costs former searches left in the kept cell records load as saved, and a leftover cost of no record is refused")
{
	if (!haveWorld("snapshot of the pathfinder's leftover costs"))
	{
		return;
	}
	Rig r(shared());
	const auto worldContext = shared().world->enterContext();
	r.frame(3);
	Pathfinder &pf = r.logic().aiWorld()->pathfinder();
	// two hordes cross each other's place, so searches run over cells the other one's members keep
	const Coord3D a = r.freeSpot(600.0f, 600.0f, 80.0f), b = r.freeSpot(1000.0f, 600.0f, 80.0f);
	Object *one = r.make("GondorFighterHorde", a.x, a.y), *two = r.make("GondorFighterHorde", b.x, b.y);
	r.frame(5);
	one->getAIUpdateInterface()->aiMoveToPosition(b, CMD_FROM_PLAYER);
	two->getAIUpdateInterface()->aiMoveToPosition(a, CMD_FROM_PLAYER);
	r.frame(15);
	auto costs = [&pf] {
		std::vector<std::uint64_t> out;
		for (const Pathfinder::LeftoverCost &c : pf.leftoverCosts())
		{
			out.push_back((std::uint64_t)c.layer << 48 | (std::uint64_t)c.cell << 16 | c.cost);
		}
		return out;
	};
	const std::vector<std::uint64_t> saved = costs();
	REQUIRE(saved.size() >= 2); // tolerance: a precondition (the searches left some; which ones is compared exactly below)

	AIXfer::IssuedIdScope ids(r.logic().getNextObjectID());
	XferSave out;
	pf.xfer(out);
	const std::vector<std::uint8_t> bytes = out.data();
	auto load = [&pf](const std::vector<std::uint8_t> &from) -> std::string {
		try
		{
			XferLoad in(from);
			pf.xfer(in);
		}
		catch (const XferException &e)
		{
			return e.what();
		}
		return "";
	};
	CHECK(load(bytes) == "");
	CHECK(costs() == saved);

	// the leftover costs end the pathfinder's bytes: a layer (1), a cell (4) and a cost (2) each
	const Pathfinder::LeftoverCost last = pf.leftoverCosts().back();
	const size_t at = bytes.size() - 7;
	REQUIRE(bytes[at] == last.layer);
	const std::string named = "pathfinder: the leftover cost " + std::to_string(last.cost) + " of cell " + std::to_string(last.cell) + " on layer ";
	std::vector<std::uint8_t> bad = bytes;
	bad[at] = 200;
	CHECK(load(bad) == named + "200 belongs to no cell info");
	bad = bytes;
	bad[at + 5] = bad[at + 6] = 0;
	CHECK(load(bad) == "pathfinder: the leftover cost 0 of cell " + std::to_string(last.cell) + " on layer " + std::to_string(last.layer) + " is none");
	bad = bytes;
	std::memcpy(&bad[at - 7], &bytes[at], 7);
	CHECK(load(bad) == named + std::to_string(last.layer) + " is out of order");
	CHECK(costs() == saved); // a refused load leaves the pathfinder as it was
}
