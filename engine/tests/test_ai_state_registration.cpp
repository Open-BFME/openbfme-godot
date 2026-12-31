// OpenBFME. GPL-3.0.
#include "doctest.h"
#include "CombatTestUtil.h"
#include "Common/StateHash.h"
#include "GameLogic/AI/AIStateMachine.h"
#include "GameLogic/Module/AIUpdate.h"

#include <stdexcept>

namespace
{
struct RegistrationProbe : AIState
{
	RegistrationProbe(AIStateMachine &machine, unsigned &checks) : AIState(machine, "RegistrationProbe"), calls(checks) {}
	StateReturnType update() override { return STATE_CONTINUE; }
	bool hasPersistentCrc() const override
	{
		++calls;
		return id() != 2;
	}
	void crcPersistent(StateHasher &hash) const override { hash.addU32(id()); }
	void xfer(Xfer &x) override { xferNoFields(x); }
	unsigned &calls;
};
}

TEST_CASE("AI state registration preserves persistent CRC order and rejects duplicate ids")
{
	combattest::CombatWorld world;
	auto *ai = world.unit("Swordsman", 'A', 300, 300)->getAIUpdateInterface();
	REQUIRE(ai != nullptr);
	unsigned checks = 0;
	AIStateMachine machine(*ai, "Register");
	auto add = [&](unsigned id) {
		machine.defineState(id, std::make_unique<RegistrationProbe>(machine, checks), id, id);
	};
	add(3);
	add(1);
	add(2);
	add(4);
	CHECK_THROWS_AS(add(1), std::logic_error);
	CHECK(machine.stateCount() == 4u);
	CHECK(checks == 4u); // One persistence check per state, formerly 1 + 2 + 3 + 4.
	std::vector<std::uint32_t> tape;
	StateHasher hash(&tape);
	machine.crc(hash);
	REQUIRE_FALSE(tape.empty());
	CHECK(tape.at(tape.size() - 3) == 1u);
	CHECK(tape.at(tape.size() - 2) == 3u);
	CHECK(tape.back() == 4u);
}
