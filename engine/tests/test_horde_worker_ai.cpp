// OpenBFME. GPL-3.0.
// HordeWorkerAIUpdate (RotWK 2.01, RW 0x89E669 and its class; see GameLogic/Module/HordeWorkerAIUpdate.h): the Rohan peasants' battalion repairs. Retail data
// on a retail map; RohanPeasantHorde's payload is ten peasants in patch 2.01.

#include "doctest.h"
#include "HudTestUtil.h"

#include "Common/Player.h"
#include "Common/Xfer.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/Combat/CombatState.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/GameMessage.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/HordeWorkerAIUpdate.h"
#include "GameLogic/Module/RepairSpecialPower.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace
{
const size_t kPeasants = 10; // InitialPayload GOOD_MEN_HORDE_SIZE

struct Scene
{
	hudtest::Rig rig;
	decltype(hudtest::shared().world->enterContext()) context;
	Object *structure = nullptr;
	ObjectID hordeID = INVALID_ID;

	explicit Scene(const char *structureName)
		: rig(hudtest::shared(), "map mp fall back 4p", "FactionMen")
		, context(hudtest::shared().world->enterContext())
	{
		rig.game->shroud().setDisplayed(false);
		rig.logic().combat().setAutoAcquireEnabled(false);
		const Coord3D at = rig.freeSpot(2800.0f, 1400.0f, 260.0f);
		structure = rig.make(structureName, at.x, at.y);
		structure->friend_onBuildComplete();
		hordeID = rig.make("RohanPeasantHorde", at.x + 180.0f, at.y)->getID();
		rig.frame(5);
		REQUIRE(ai());
		REQUIRE(members() == kPeasants);
	}
	Object &horde()
	{
		Object *o = rig.logic().findObjectByID(hordeID);
		REQUIRE(o);
		return *o;
	}
	HordeWorkerAIUpdate *ai() { return dynamic_cast<HordeWorkerAIUpdate *>(horde().getAIUpdateInterface()); }
	size_t members() { return horde().getContain()->getContainedItemsList()->size(); }
	size_t away() { return horde().getContain()->getHordeContainInterface()->membersEntering().size(); }
	float health() { return structure->getBodyModule()->getHealth(); }
	float maxHealth() { return structure->getBodyModule()->getMaxHealth(); }
	void damageTo(float ratio)
	{
		auto *body = dynamic_cast<ActiveBody *>(structure->getBodyModule());
		REQUIRE(body);
		body->internalChangeHealth(maxHealth() * ratio - health());
	}
	bool until(const std::function<bool()> &done, int frames)
	{
		for (int i = 0; i < frames && !done(); ++i)
		{
			rig.frame(1);
		}
		return done();
	}
	// the Repair button (RW 0x8CCB85)
	void pressRepair()
	{
		auto *power = dynamic_cast<RepairSpecialPower *>(horde().findModule("RepairSpecialPower"));
		REQUIRE(power);
		power->doSpecialPowerAtObject(structure, 0);
	}
};
} // namespace

TEST_CASE("HordeWorkerAIUpdate retail: the Repair button sends the peasants to a damaged barracks; they repair it and return to their battalion")
{
	if (!hudtest::haveWorld("horde worker repair"))
	{
		return;
	}
	Scene s("GondorBarracks");
	s.damageTo(0.9f);
	s.pressRepair();
	CHECK(s.ai()->approachTarget() == s.structure->getID());
	CHECK(s.ai()->repairTarget() == s.structure->getID());
	CHECK(s.ai()->working());
	CHECK(s.members() == kPeasants);
	REQUIRE(s.until([&] { return s.away() == kPeasants; }, 400));
	CHECK(s.members() == 0u);
	CHECK(s.ai()->approachTarget() == INVALID_ID);
	CHECK(s.ai()->repairTarget() == s.structure->getID());
	REQUIRE(s.until([&] { return s.health() == s.maxHealth(); }, 2000));
	REQUIRE(s.until([&] { return s.members() == kPeasants; }, 5));
	CHECK(s.away() == 0u);
	CHECK(s.ai()->repairTarget() == INVALID_ID);
	s.rig.frame(2);
	CHECK_FALSE(s.ai()->working());
}

TEST_CASE("HordeWorkerAIUpdate retail: a repair order by message works too, and another order calls the peasants back")
{
	if (!hudtest::haveWorld("horde worker order"))
	{
		return;
	}
	Scene s("GondorBarracks");
	s.damageTo(0.3f);
	GameMessage select(MSG_CREATE_SELECTED_GROUP, s.rig.index());
	select.appendBooleanArgument(true);
	select.appendObjectIDArgument(s.hordeID);
	s.rig.game->commands().append(select);
	GameMessage repair(MSG_DO_REPAIR, s.rig.index());
	repair.appendObjectIDArgument(s.structure->getID());
	s.rig.game->commands().append(repair);
	REQUIRE(s.until([&] { return s.away() == kPeasants; }, 400));
	// the same order again changes nothing (RW 0x89EA28)
	CHECK_FALSE(s.ai()->aiRepair(*s.structure, CMD_FROM_PLAYER));
	CHECK(s.away() == kPeasants);
	Coord3D goal = *s.horde().getPosition();
	goal.x += 150.0f;
	s.ai()->aiMoveToPosition(goal, CMD_FROM_PLAYER);
	CHECK(s.away() == 0u);
	CHECK(s.members() == kPeasants);
	CHECK(s.ai()->repairTarget() == INVALID_ID);
	CHECK_FALSE(s.ai()->working());
	const float left = s.health();
	s.rig.frame(20);
	CHECK(s.health() == left); // the repair stopped
	CHECK_FALSE(s.health() == s.maxHealth());
}

TEST_CASE("HordeWorkerAIUpdate retail: no peasant leaves for a structure without a WorkerName (MenWallSegmentSmall, RW 0x8564F6) or a whole one")
{
	if (!hudtest::haveWorld("horde worker refusals"))
	{
		return;
	}
	for (const char *name : { "MenWallSegmentSmall", "GondorBarracks" })
	{
		CAPTURE(name);
		Scene s(name);
		if (std::string(name) == "MenWallSegmentSmall")
		{
			s.damageTo(0.5f);
		}
		s.pressRepair();
		bool left = false;
		s.until([&] { left = left || s.away() != 0u; return false; }, 300);
		CHECK((s.health() == s.maxHealth()) == (std::string(name) == "GondorBarracks")); // the wall is still damaged
		CHECK_FALSE(left);
		CHECK(s.ai()->approachTarget() == INVALID_ID); // it walked there
		CHECK(s.members() == kPeasants);
	}
}

TEST_CASE("HordeWorkerAIUpdate retail: the order to enter a damaged tower repairs it first (RW 0x89E990)")
{
	if (!hudtest::haveWorld("horde worker enter"))
	{
		return;
	}
	Scene s("MenGarrisonTowerExpansion");
	s.damageTo(0.95f);
	REQUIRE(s.ai()->aiEnter(s.structure, CMD_FROM_PLAYER));
	CHECK(s.ai()->enterTarget() == s.structure->getID());
	CHECK(s.ai()->approachTarget() == s.structure->getID());
	REQUIRE(s.until([&] { return s.away() == kPeasants; }, 400));
	CHECK(s.horde().getContainedBy() == nullptr);
	REQUIRE(s.until([&] { return s.health() == s.maxHealth(); }, 2000));
	REQUIRE(s.until([&] { return s.horde().getContainedBy() == s.structure; }, 600));
	CHECK(s.ai()->enterTarget() == INVALID_ID);
}

TEST_CASE("HordeWorkerAIUpdate retail: a game saved during the approach and during the repair resumes to the same frames")
{
	if (!hudtest::haveWorld("horde worker save"))
	{
		return;
	}
	Scene s("GondorBarracks");
	s.damageTo(0.5f);
	s.pressRepair();
	for (const size_t gone : { (size_t)0, kPeasants })
	{
		CAPTURE(gone);
		REQUIRE(s.until([&] { return s.away() == gone; }, 400));
		const ObjectID structureID = s.structure->getID();
		std::vector<std::uint8_t> snapshot;
		std::string error;
		REQUIRE_MESSAGE(s.rig.logic().saveSnapshot(snapshot, &error), error);
		std::vector<std::uint32_t> hashes;
		for (int i = 0; i < 60; ++i)
		{
			s.rig.frame(1);
			hashes.push_back(s.rig.logic().computeStateHash());
		}
		REQUIRE_MESSAGE(s.rig.game->loadSnapshot(snapshot, &error), error);
		s.structure = s.rig.logic().findObjectByID(structureID);
		REQUIRE(s.structure);
		CHECK(s.ai()->repairTarget() == structureID);
		for (const std::uint32_t hash : hashes)
		{
			s.rig.frame(1);
			CHECK(s.rig.logic().computeStateHash() == hash);
		}
	}
}

TEST_CASE("HordeWorkerAIUpdate retail: a module saved while it still ran as the base AI loads, without a repair")
{
	if (!hudtest::haveWorld("horde worker old save"))
	{
		return;
	}
	Scene s("GondorBarracks");
	HordeWorkerAIUpdate &ai = *s.ai();
	XferSave module, state;
	ai.AIUpdateInterface::xfer(module); // what the base AI wrote: the module list's part and the AI state's
	ai.AIUpdateInterface::xferAIStateBody(state);
	s.damageTo(0.5f);
	s.pressRepair();
	REQUIRE(ai.repairTarget() == s.structure->getID());
	XferLoad moduleIn(module.data()), stateIn(state.data());
	ai.xfer(moduleIn);
	ai.xferAIState(stateIn);
	CHECK(moduleIn.atEnd());
	CHECK(stateIn.atEnd());
	CHECK(ai.approachTarget() == INVALID_ID);
	CHECK(ai.repairTarget() == INVALID_ID);
	CHECK_FALSE(ai.working());
	// from here on it saves its own state
	s.pressRepair();
	XferSave now;
	ai.xferAIState(now);
	XferLoad nowIn(now.data());
	ai.xferAIState(nowIn);
	CHECK(nowIn.atEnd());
	CHECK(ai.repairTarget() == s.structure->getID());
}
