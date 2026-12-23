// OpenBFME. GPL-3.0.
// Unit tests for StealthUpgrade (RotWK RW 0x65A472; BFME2 0x004B53C5 / 0x004B53D2).

#include "doctest.h"

#include "CombatTestUtil.h"
#include "Common/StateHash.h"
#include "Common/Upgrade.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/StealthUpgrade.h"
#include "GameLogic/Object/Object.h"
#include "GameLogic/ObjectTemplateInfo.h"

namespace
{
const char *kStealthUpgradeIni = R"(
Upgrade Upgrade_ElvenCloak
  Type = OBJECT
End

Object CloakedScout
  KindOf = PRELOAD SELECTABLE CAN_ATTACK SCORE INFANTRY
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 200
  End
  Behavior = StealthUpgrade ModuleTag_Stealth
    TriggeredBy = Upgrade_ElvenCloak
  End
End
)";

StealthUpgrade *findStealthUpgrade(Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if (auto *u = dynamic_cast<StealthUpgrade *>(m.get()))
		{
			return u;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("StealthUpgrade: sets CAN_STEALTH on upgrade grant and clears it on removal")
{
	combattest::CombatWorld world("");
	REQUIRE(world.w.load(kStealthUpgradeIni, INI_LOAD_OVERWRITE, "stealth_upgrade.ini").empty());
	const UpgradeTemplate *cloak = TheUpgradeCenter->findUpgrade("Upgrade_ElvenCloak");
	REQUIRE(cloak != nullptr);

	const unsigned canStealth = static_cast<unsigned>(ObjectTemplateInfoBuilder::objectStatusIndex("CAN_STEALTH"));
	REQUIRE(canStealth == 0x12u);

	Object *scout = world.unit("CloakedScout", 'A', 100.0f, 100.0f);
	REQUIRE(scout != nullptr);
	CHECK(scout->testStatus(canStealth) == false);

	scout->giveUpgrade("Upgrade_ElvenCloak");
	CHECK(scout->testStatus(canStealth) == true);

	scout->removeUpgrade(cloak);
	CHECK(scout->testStatus(canStealth) == false);
}

TEST_CASE("StealthUpgrade: xfer and crc round-trip cleanly")
{
	combattest::CombatWorld world("");
	REQUIRE(world.w.load(kStealthUpgradeIni, INI_LOAD_OVERWRITE, "stealth_upgrade.ini").empty());

	Object *scout = world.unit("CloakedScout", 'A', 100.0f, 100.0f);
	REQUIRE(scout != nullptr);
	scout->giveUpgrade("Upgrade_ElvenCloak");
	StealthUpgrade *mod = findStealthUpgrade(*scout);
	REQUIRE(mod != nullptr);

	StateHasher before;
	mod->crc(before);

	XferSave saved;
	mod->xfer(saved);

	XferLoad loader(saved.data());
	CHECK_NOTHROW(mod->xfer(loader));
	CHECK(loader.atEnd());

	StateHasher after;
	mod->crc(after);
	CHECK(after.value() == before.value());
}
