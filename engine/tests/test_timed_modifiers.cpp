// OpenBFME unit tests: how a ModifierList ends (AttributeModifierPoolUpdate: update RW 0x80585F / BFME2 0x803CA8, remove RW 0x8052FB / BFME2 0x803744), its
// delayed upgrade, and the saves made while the pool had no update. A logic frame is 200 ms.

#include "doctest.h"

#include "MoveTestUtil.h"

#include "Common/StateHash.h"
#include "Common/Upgrade.h"
#include "Common/Xfer.h"
#include "GameClient/FXList.h"
#include "GameLogic/AttributeModifiers.h"
#include "GameLogic/Combat/CombatNames.h"
#include "GameLogic/Damage.h"
#include "GameLogic/FXEvents.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Object/AttributeModifierPool.h"
#include "GameLogic/SnapshotXfer.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace
{
const char kLists[] =
	"FXList FX_TestStoneEnds\nEnd\n"
	"ModifierList TestStone\n"
	"  Category = SPELL\n"
	"  Duration = 2000\n"
	"  Modifier = ARMOR 50%\n"
	"  ModelCondition = STONED\n"
	"  EndFX = FX_TestStoneEnds\n"
	"End\n"
	"ModifierList TestSnowbind\n"
	"  Category = SPELL\n"
	"  Duration = 1000\n"
	"  Modifier = SPEED 10%\n"
	"  ModelCondition = SNOW\n"
	"End\n"
	"ModifierList TestHealth\n"
	"  Category = BUFF\n"
	"  Duration = 1000\n"
	"  Modifier = HEALTH 100\n"
	"End\n"
	"ModifierList TestHealthMult\n"
	"  Category = BUFF\n"
	"  Duration = 0\n"
	"  Modifier = HEALTH_MULT 200%\n"
	"End\n"
	"ModifierList TestDraft\n"
	"  Category = SPELL\n"
	"  Duration = 0\n"
	"  Modifier = ARMOR 10%\n"
	"  Upgrade = Upgrade_TestDrafted Delay:1000\n"
	"End\n";

const char kObjects2[] =
	"Upgrade Upgrade_TestDrafted\n  Type = OBJECT\nEnd\n"
	"Object ModMan\n"
	"  KindOf = SELECTABLE INFANTRY\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 1000\n"
	"  End\n"
	"  Behavior = AttributeModifierPoolUpdate ModuleTag_Pool\n"
	"  End\n"
	"End\n";

struct ModWorld : movetest::MoveWorld
{
	FXListStore fx;
	FXListStore *savedFx = TheFXListStore;
	AttributeModifierStore modifiers;
	AttributeModifierStore *saved = TheAttributeModifierStore;
	Object *man = nullptr;
	ObjectID id = INVALID_ID;
	ModWorld()
	{
		TheFXListStore = &fx;
		w.fx.env.blocks.registerBlock("FXList", [](INI *ini) { ParseFXListDefinitionGlobal(ini); });
		modifiers.registerBlock(w.fx.env.blocks);
		TheAttributeModifierStore = &modifiers;
		std::string error = w.load(kObjects2);
		REQUIRE_MESSAGE(error.empty(), error);
		error = w.load(kLists);
		REQUIRE_MESSAGE(error.empty(), error);
		buildMap();
		man = spawn("ModMan", 300.0f, 300.0f);
		REQUIRE(man);
		id = man->getID();
		run(1);
	}
	~ModWorld()
	{
		TheAttributeModifierStore = saved;
		TheFXListStore = savedFx;
	}
	void run(int n)
	{
		for (int i = 0; i < n; ++i)
		{
			logic->runLogicFrame();
		}
	}
	AttributeModifierPool &pool() const
	{
		AttributeModifierPool *p = dynamic_cast<AttributeModifierPool *>(man->findModule("AttributeModifierPoolUpdate"));
		REQUIRE(p);
		return *p;
	}
	bool shows(const char *condition) const { return man->testModelCondition(CombatNames::modelCondition(condition)); }
	bool drafted() const { return man->hasUpgrade(TheUpgradeCenter->findUpgrade("Upgrade_TestDrafted")); }
};

// the pool as it was before its update was ported: a BehaviorModule with the version 1 layout
class PoolBeforeUpdate : public BehaviorModule
{
public:
	OBFME_MODULE_XFER(PoolBeforeUpdate)
	struct Entry
	{
		int index;
		std::string name;
		unsigned expire;
	};
	PoolBeforeUpdate(Thing *thing, const ModuleData *data, std::vector<Entry> entries, int spells)
		: BehaviorModule(thing, data)
		, m_entries(std::move(entries))
		, m_spells(spells)
	{
	}

private:
	std::vector<Entry> m_entries;
	int m_spells;
};
void PoolBeforeUpdate::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	xferBehaviorModule(x);
	SnapshotXfer::each(x, m_entries, 9, [&](Entry &e) {
		x.xferInt(&e.index);
		x.xferAsciiString(&e.name);
		x.xferUnsignedInt(&e.expire);
	});
	unsigned wake = 0x3FFFFFFFu;
	x.xferUnsignedInt(&wake);
	for (int c = 0; c < 15; ++c)
	{
		unsigned disabled = 0;
		x.xferUnsignedInt(&disabled);
	}
	for (int c = 0; c < 15; ++c)
	{
		int count = c == 3 ? m_spells : 0; // SPELL
		x.xferInt(&count);
	}
}
} // namespace

TEST_CASE("timed modifiers: a list that runs out takes its model condition, its entry and its category count with it, and plays its EndFX (RW 0x80585F)")
{
	ModWorld f;
	for (int round = 0; round < 2; ++round) // the second round: the same list again is a new entry
	{
		CAPTURE(round);
		REQUIRE(f.man->addAttributeModifier("TestStone", -1));
		const unsigned end = f.logic->getFrame() + 10u; // 2000 ms
		CHECK(f.shows("STONED"));
		CHECK(f.pool().categoryCount(3) == 1);
		int played = 0;
		while (f.pool().hasList("TestStone") && f.logic->getFrame() < end + 5u)
		{
			CHECK(f.shows("STONED"));
			f.run(1);
			for (const FXEvent &e : f.logic->fxEvents().frameEvents())
			{
				played += *e.fxList == "FX_TestStoneEnds" ? 1 : 0;
			}
		}
		CHECK(f.logic->getFrame() == end);
		CHECK_FALSE(f.shows("STONED"));
		CHECK(f.pool().entryCount() == 0u);
		CHECK(f.pool().categoryCount(3) == 0);
		CHECK(played == 1);
	}
}

TEST_CASE("timed modifiers: SNOW ends with its list, but on a snowy map RotWK keeps it (RW 0x8058F9 .. 0x805928) and BFME2 does not")
{
	for (const bool snowy : { false, true })
	{
		for (const GameEdition edition : { GameEdition::RotWK201, GameEdition::BFME2_106 })
		{
			CAPTURE(snowy);
			CAPTURE(gameEditionName(edition));
			ModWorld f;
			f.logic->setEdition(edition);
			f.logic->settings().snowy = snowy;
			REQUIRE(f.man->addAttributeModifier("TestSnowbind", -1));
			CHECK(f.shows("SNOW"));
			f.run(10);
			CHECK(f.pool().entryCount() == 0u);
			CHECK(f.shows("SNOW") == (snowy && edition == GameEdition::RotWK201));
		}
	}
}

TEST_CASE("timed modifiers: the health a list gave stays when it runs out and goes when it is removed (RW 0x80585F has no health step, RW 0x8052FB has)")
{
	ModWorld f;
	const BodyModuleInterface *body = f.man->getBodyModule();
	REQUIRE(f.man->addAttributeModifier("TestHealth", -1));
	CHECK(body->getMaxHealth() == 1100.0f);
	f.run(10);
	CHECK(f.pool().entryCount() == 0u);
	CHECK(body->getMaxHealth() == 1100.0f);

	REQUIRE(f.man->addAttributeModifier("TestHealthMult", -1));
	CHECK(body->getMaxHealth() == 2200.0f);
	REQUIRE(f.man->addAttributeModifier("TestHealth", -1)); // 100 times the multiplier in force
	CHECK(body->getMaxHealth() == 2400.0f);
	f.man->removeAttributeModifier("TestHealth");
	CHECK(body->getMaxHealth() == 2200.0f);
	f.man->removeAttributeModifier("TestHealthMult");
	CHECK(body->getMaxHealth() == 1100.0f);
	CHECK(body->getHealth() == 1100.0f);
	CHECK(f.pool().categoryCount(7) == 0); // BUFF
}

TEST_CASE("timed modifiers: a list's delayed upgrade is given after its delay, and the list stays (Upgrade_Drafted, RW 0x805A14)")
{
	ModWorld f;
	REQUIRE(f.man->addAttributeModifier("TestDraft", -1));
	const unsigned due = f.logic->getFrame() + 5u; // 1000 ms
	while (!f.drafted() && f.logic->getFrame() < due + 5u)
	{
		f.run(1);
	}
	CHECK(f.drafted());
	CHECK(f.logic->getFrame() == due);
	CHECK(f.pool().hasList("TestDraft"));
	CHECK(f.pool().friend_getNextCallFrame() == (UnsignedInt)UPDATE_SLEEP_FOREVER);
}

TEST_CASE("timed modifiers: a game saved before the pool had an update loads; its overdue list ends and its upgrade is given")
{
	ModWorld f;
	f.run(20);
	Object::ModelConditionBits stoned{};
	const int bit = CombatNames::modelCondition("STONED");
	stoned[(size_t)bit / 32u] |= 1u << ((unsigned)bit % 32u);
	f.man->clearAndSetModelConditionFlags(Object::ModelConditionBits{}, stoned);
	AttributeModifierPool &now = f.pool();
	f.logic->friend_replaceUpdateModule(&now, nullptr);
	std::vector<PoolBeforeUpdate::Entry> entries = { { f.modifiers.findIndex("TestStone"), "TestStone", 10u }, { f.modifiers.findIndex("TestDraft"), "TestDraft", 0x3FFFFFFFu } };
	f.man->friend_replaceModule(&now, std::make_unique<PoolBeforeUpdate>(f.man, now.getModuleData(), std::move(entries), 2));
	std::vector<std::uint8_t> saved;
	std::string error;
	REQUIRE_MESSAGE(f.logic->saveSnapshot(saved, &error), error);

	REQUIRE_MESSAGE(f.logic->loadSnapshot(saved, &error), error);
	f.man = f.logic->findObjectByID(f.id);
	REQUIRE(f.man);
	CHECK(f.shows("STONED"));
	CHECK(f.pool().entryCount() == 2u);
	f.run(2);
	CHECK_FALSE(f.shows("STONED"));
	CHECK_FALSE(f.pool().hasList("TestStone"));
	CHECK(f.pool().hasList("TestDraft"));
	CHECK(f.pool().categoryCount(3) == 1);
	CHECK(f.drafted());

	// a save of the loaded game is the new layout: the same state after a load, a running list included
	REQUIRE(f.man->addAttributeModifier("TestStone", -1));
	REQUIRE_MESSAGE(f.logic->saveSnapshot(saved, &error), error);
	const std::uint32_t hash = f.logic->computeStateHash();
	f.run(3);
	REQUIRE_MESSAGE(f.logic->loadSnapshot(saved, &error), error);
	CHECK(f.logic->computeStateHash() == hash);
	f.man = f.logic->findObjectByID(f.id);
	REQUIRE(f.man);
	f.run(11);
	CHECK_FALSE(f.shows("STONED"));
	CHECK(f.pool().entryCount() == 1u);
}
