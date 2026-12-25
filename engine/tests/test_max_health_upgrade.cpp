// OpenBFME. GPL-3.0.
// Unit tests for MaxHealthUpgrade (RotWK RW 0x65A66A / 0xC6F24C; BFME2 0x004B6357 / 0x004B638A).

#include "doctest.h"

#include "CombatTestUtil.h"
#include "Common/StateHash.h"
#include "Common/Upgrade.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Module/MaxHealthUpgrade.h"
#include "GameLogic/Object/Object.h"

namespace
{
const char *kMaxHealthIni = R"(
Upgrade Upgrade_BonusHP
  Type = OBJECT
End

Object HealthUnitSame
  KindOf = PRELOAD SELECTABLE CAN_ATTACK SCORE INFANTRY
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 200
  End
  Behavior = MaxHealthUpgrade ModuleTag_HP
    TriggeredBy = Upgrade_BonusHP
    AddMaxHealth = 100
    ChangeType = SAME_CURRENTHEALTH
  End
End

Object HealthUnitRatio
  KindOf = PRELOAD SELECTABLE CAN_ATTACK SCORE INFANTRY
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 200
  End
  Behavior = MaxHealthUpgrade ModuleTag_HP
    TriggeredBy = Upgrade_BonusHP
    AddMaxHealth = 200
    ChangeType = PRESERVE_RATIO
  End
End

Object HealthUnitAdd
  KindOf = PRELOAD SELECTABLE CAN_ATTACK SCORE INFANTRY
  Body = ActiveBody ModuleTag_Body
    MaxHealth = 200
  End
  Behavior = MaxHealthUpgrade ModuleTag_HP
    TriggeredBy = Upgrade_BonusHP
    AddMaxHealth = 150
    ChangeType = ADD_CURRENT_HEALTH_TOO
  End
End
)";

MaxHealthUpgrade *findMaxHealth(Object &obj)
{
	for (const std::unique_ptr<BehaviorModule> &m : obj.modules())
	{
		if (auto *u = dynamic_cast<MaxHealthUpgrade *>(m.get()))
		{
			return u;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("MaxHealthUpgrade: SAME_CURRENTHEALTH, PRESERVE_RATIO, ADD_CURRENT_HEALTH_TOO and removal")
{
	combattest::CombatWorld world("");
	REQUIRE(world.w.load(kMaxHealthIni, INI_LOAD_OVERWRITE, "max_health_upgrade.ini").empty());
	const UpgradeTemplate *bonusHP = TheUpgradeCenter->findUpgrade("Upgrade_BonusHP");
	REQUIRE(bonusHP != nullptr);

	// SAME_CURRENTHEALTH: max rises from 200 to 300, current stays 100; removal lowers max back to 200, current stays 100.
	Object *uSame = world.unit("HealthUnitSame", 'A', 100.0f, 100.0f);
	REQUIRE(uSame != nullptr);
	BodyModuleInterface *bSame = uSame->getBodyModule();
	REQUIRE(bSame != nullptr);
	bSame->setInitialHealth(50);
	uSame->giveUpgrade("Upgrade_BonusHP");
	CHECK(bSame->getMaxHealth() == 300.0f);
	CHECK(bSame->getHealth() == 100.0f);
	uSame->removeUpgrade(bonusHP);
	CHECK(bSame->getMaxHealth() == 200.0f);
	CHECK(bSame->getHealth() == 100.0f);

	// PRESERVE_RATIO: at 50% (100/200), +200 max -> 200/400; removal -> 100/200.
	Object *uRatio = world.unit("HealthUnitRatio", 'A', 120.0f, 100.0f);
	REQUIRE(uRatio != nullptr);
	BodyModuleInterface *bRatio = uRatio->getBodyModule();
	REQUIRE(bRatio != nullptr);
	bRatio->setInitialHealth(50);
	uRatio->giveUpgrade("Upgrade_BonusHP");
	CHECK(bRatio->getMaxHealth() == 400.0f);
	CHECK(bRatio->getHealth() == 200.0f);
	uRatio->removeUpgrade(bonusHP);
	CHECK(bRatio->getMaxHealth() == 200.0f);
	CHECK(bRatio->getHealth() == 100.0f);

	// ADD_CURRENT_HEALTH_TOO: at 100/200, +150 max -> 250/350; removal -> 100/200.
	Object *uAdd = world.unit("HealthUnitAdd", 'A', 140.0f, 100.0f);
	REQUIRE(uAdd != nullptr);
	BodyModuleInterface *bAdd = uAdd->getBodyModule();
	REQUIRE(bAdd != nullptr);
	bAdd->setInitialHealth(50);
	uAdd->giveUpgrade("Upgrade_BonusHP");
	CHECK(bAdd->getMaxHealth() == 350.0f);
	CHECK(bAdd->getHealth() == 250.0f);
	uAdd->removeUpgrade(bonusHP);
	CHECK(bAdd->getMaxHealth() == 200.0f);
	CHECK(bAdd->getHealth() == 100.0f);
}

TEST_CASE("MaxHealthUpgrade: xfer and crc round-trip cleanly")
{
	combattest::CombatWorld world("");
	REQUIRE(world.w.load(kMaxHealthIni, INI_LOAD_OVERWRITE, "max_health_upgrade.ini").empty());

	Object *u = world.unit("HealthUnitAdd", 'A', 100.0f, 100.0f);
	REQUIRE(u != nullptr);
	u->giveUpgrade("Upgrade_BonusHP");
	MaxHealthUpgrade *mod = findMaxHealth(*u);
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
