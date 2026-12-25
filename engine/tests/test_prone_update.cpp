// OpenBFME. GPL-3.0.
// Unit tests for ProneUpdate (RotWK RW 0x659D0C / 0xC6829C; BFME2 0x0049FF50 / 0x0049FF78 / 0x0049FFA0 / 0x0049FFB9).

#include "doctest.h"

#include "CombatTestUtil.h"
#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/ProneUpdate.h"
#include "GameLogic/Module/SlavedUpdate.h"
#include "GameLogic/Object/Object.h"

namespace
{
const char *kProneIni = R"(
Object ProneSlave
  KindOf = PRELOAD SELECTABLE CAN_ATTACK SCORE INFANTRY
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 200
  End
  Behavior = AIUpdateInterface ModuleTag_AI
  End
  Behavior = SlavedUpdate ModuleTag_Slaved
  End
  Behavior = ProneUpdate ModuleTag_Prone
    DamageToFramesRatio = 0.5
  End
End
)";

ProneUpdate *findProne(Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if (auto *p = dynamic_cast<ProneUpdate *>(m.get()))
		{
			return p;
		}
	}
	return nullptr;
}

SlavedUpdate *findSlaved(Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if (auto *s = dynamic_cast<SlavedUpdate *>(m.get()))
		{
			return s;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("ProneUpdate: SlavedUpdate::onSlaverDamage triggers goProne, sets PRONE + NO_ATTACK, and clears after countdown")
{
	combattest::CombatWorld world("");
	const std::string err = world.w.load(kProneIni, INI_LOAD_OVERWRITE, "prone_update.ini");
	REQUIRE_MESSAGE(err.empty(), err);

	Object *unit = world.unit("ProneSlave", 'A', 100.0f, 100.0f);
	REQUIRE(unit != nullptr);
	ProneUpdate *prone = findProne(*unit);
	SlavedUpdate *slaved = findSlaved(*unit);
	REQUIRE(prone != nullptr);
	REQUIRE(slaved != nullptr);

	const int kProneBit = CombatNames::modelCondition("PRONE");
	const unsigned kNoAttackBit = static_cast<unsigned>(CombatNames::status("NO_ATTACK"));
	CHECK(unit->testModelCondition(kProneBit) == false);
	CHECK(unit->testStatus(kNoAttackBit) == false);
	CHECK(prone->proneFrames() == 0);

	// 6 damage * 0.5 DamageToFramesRatio = 3 frames prone.
	DamageInfo dmg{};
	dmg.m_output.m_actualDamageDealt = 6.0f;
	slaved->onSlaverDamage(dmg);

	CHECK(prone->proneFrames() == 3);
	CHECK(unit->testModelCondition(kProneBit) == true);
	CHECK(unit->testStatus(kNoAttackBit) == true);

	world.logic->runLogicFrame();
	CHECK(prone->proneFrames() == 2);
	CHECK(unit->testModelCondition(kProneBit) == true);
	CHECK(unit->testStatus(kNoAttackBit) == true);

	world.logic->runLogicFrame();
	CHECK(prone->proneFrames() == 1);
	CHECK(unit->testModelCondition(kProneBit) == true);

	world.logic->runLogicFrame();
	CHECK(prone->proneFrames() == 0);
	CHECK(unit->testModelCondition(kProneBit) == false);
	CHECK(unit->testStatus(kNoAttackBit) == false);

	// Dead slave is rejected by AIUpdateInterface::acceptCommand and does not go prone.
	unit->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	slaved->onSlaverDamage(dmg);
	CHECK(prone->proneFrames() == 0);
	CHECK(unit->testModelCondition(kProneBit) == false);
	CHECK(unit->testStatus(kNoAttackBit) == false);
}

TEST_CASE("ProneUpdate: xfer and crc round-trip cleanly")
{
	combattest::CombatWorld world("");
	const std::string err = world.w.load(kProneIni, INI_LOAD_OVERWRITE, "prone_update.ini");
	REQUIRE_MESSAGE(err.empty(), err);

	Object *unit = world.unit("ProneSlave", 'A', 100.0f, 100.0f);
	REQUIRE(unit != nullptr);
	ProneUpdate *prone = findProne(*unit);
	REQUIRE(prone != nullptr);

	DamageInfo dmg{};
	dmg.m_output.m_actualDamageDealt = 10.0f;
	prone->goProne(dmg);
	CHECK(prone->proneFrames() == 5);

	StateHasher before;
	prone->crc(before);

	XferSave saved;
	prone->xfer(saved);

	XferLoad loader(saved.data());
	CHECK_NOTHROW(prone->xfer(loader));
	CHECK(loader.atEnd());
	CHECK(prone->proneFrames() == 5);

	StateHasher after;
	prone->crc(after);
	CHECK(after.value() == before.value());
}
