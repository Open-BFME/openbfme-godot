// OpenBFME unit tests. GPL-3.0.
// The ten special power and upgrade modules WeaponSetSpecialAbilityUpdate, ScaleWallSpecialAbilityUpdate, GiveOrRestoreUpgradeSpecialPower,
// EvacuateGarrisonSpecialPower, DefectorSpecialPower, CashHackSpecialPower, DelayedUpgrade, DelayedWeaponSetUpgradeUpdate, GarrisonUpgrade and RadarUpgrade
// (addresses in each module's header). No stock object has one, so every object here is made up. Both editions run the same code: each case runs in both.

#include "doctest.h"

#include "CombatTestUtil.h"

#include "Common/GameEdition.h"
#include "Common/Player.h"
#include "Common/Science.h"
#include "Common/ScoreKeeper.h"
#include "Common/SpecialPower.h"
#include "Common/StateHash.h"
#include "Common/Upgrade.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/AI/AIGarrisonStates.h"
#include "GameLogic/Construction.h"
#include "GameLogic/Module/CashHackSpecialPower.h"
#include "GameLogic/Module/CastleModules.h"
#include "GameLogic/Module/DefectorSpecialPower.h"
#include "GameLogic/Module/DelayedUpgrade.h"
#include "GameLogic/Module/DelayedWeaponSetUpgradeUpdate.h"
#include "GameLogic/Module/EvacuateGarrisonSpecialPower.h"
#include "GameLogic/Module/GarrisonUpgrade.h"
#include "GameLogic/Module/GiveOrRestoreUpgradeSpecialPower.h"
#include "GameLogic/Module/RadarUpgrade.h"
#include "GameLogic/Module/ScaleWallSpecialAbilityUpdate.h"
#include "GameLogic/Module/WeaponSetSpecialAbilityUpdate.h"
#include "GameLogic/Object/Contain/OpenContainRuntime.h"
#include "GameLogic/ObjectTemplateInfo.h"
#include "GameLogic/SpellStores.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace
{
const char kPowers[] =
	"Rank 1\n  SkillPointsNeededDefault = 0\nEnd\n"
	"Science SCIENCE_Hack\nEnd\n"
	"Science SCIENCE_BigHack\nEnd\n"
	"SpecialPower TestPower\n"
	"  Enum = SPECIAL_GENERAL_TARGETLESS\n"
	"  ReloadTime = 10000\n" // 50 frames
	"End\n"
	"Upgrade Upgrade_Test\n  Type = OBJECT\nEnd\n"
	"Upgrade Upgrade_Give\n  Type = OBJECT\nEnd\n"
	"Upgrade Upgrade_Restore\n  Type = OBJECT\nEnd\n";

// a soldier with one more behaviour, or a building with some
std::string soldier(const std::string &name, const std::string &behaviour)
{
	return "Object " + name + "\n"
		"  KindOf = INFANTRY SELECTABLE CAN_ATTACK\n  TransportSlotCount = 1\n"
		"  Geometry = CYLINDER\n  GeometryMajorRadius = 8\n  GeometryMinorRadius = 8\n  GeometryHeight = 20\n"
		"  WeaponSet\n    Conditions = None\n    Weapon = PRIMARY SlowSword\n  End\n"
		"  WeaponSet\n    Conditions = SPECIAL_ONE\n    Weapon = PRIMARY BowWeapon\n  End\n"
		"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n  End\n"
		"  Behavior = AIUpdateInterface ModuleTag_AI\n  End\n"
		"  LocomotorSet\n    Locomotor = WalkerLoco\n    Condition = SET_NORMAL\n    Speed = 55\n  End\n"
		"  Behavior = SpecialPowerModule ModuleTag_Power\n    SpecialPowerTemplate = TestPower\n    UpdateModuleStartsAttack = Yes\n  End\n"
		+ behaviour + "End\n";
}

std::string building(const std::string &name, const std::string &behaviours)
{
	return "Object " + name + "\n"
		"  KindOf = STRUCTURE SELECTABLE IMMOBILE\n"
		"  Geometry = BOX\n  GeometryMajorRadius = 20\n  GeometryMinorRadius = 20\n  GeometryHeight = 20\n"
		"  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 500\n  End\n"
		+ behaviours + "End\n";
}

// a special ability without a target, a range or a facing: it unpacks (1000 ms = 5 frames), triggers, and is over
std::string ability(const std::string &cls, const std::string &extra)
{
	return "  Behavior = " + cls + " ModuleTag_Ability\n"
		"    SpecialPowerTemplate = TestPower\n    IgnoreFacingCheck = Yes\n    UnpackTime = 1000\n    PackTime = 0\n    PreparationTime = 0\n" + extra + "  End\n";
}

std::string upgrade(const std::string &cls, const std::string &extra = "")
{
	return "  Behavior = " + cls + " ModuleTag_Upgrade\n    TriggeredBy = Upgrade_Test\n" + extra + "  End\n";
}

struct BatchWorld
{
	combattest::CombatWorld world;
	SpellStores stores;

	BatchWorld(GameEdition edition, const std::string &objects)
		: world("")
		, stores(world.w.keys)
	{
		stores.install();
		SpellStores::registerBlocks(world.w.fx.env.blocks);
		world.logic->setEdition(edition);
		std::string err = world.w.load(kPowers, INI_LOAD_OVERWRITE, "powers.ini");
		REQUIRE_MESSAGE(err.empty(), err);
		err = world.w.load(objects, INI_LOAD_OVERWRITE, "batch_d.ini");
		REQUIRE_MESSAGE(err.empty(), err);
	}
	~BatchWorld() { stores.uninstall(); }

	const SpecialPowerTemplate *power() { return stores.specialPowers().findSpecialPowerTemplate("TestPower"); }
	const UpgradeTemplate *upgradeNamed(const char *name) { return TheUpgradeCenter->findUpgrade(name); }
	void giveTest(Object *o) { o->giveUpgrade(upgradeNamed("Upgrade_Test")); }
	ScienceType science(const char *name) { return stores.sciences().getScienceFromInternalName(name); }
	// runs the logic until `pred`; false when it does not come true within `limit` frames
	template <class Pred>
	bool reaches(Pred pred, int limit = 40)
	{
		world.runUntil(pred, limit);
		return pred();
	}
	bool stopNoted(const std::string &id)
	{
		const std::vector<std::string> stops = world.logic->report().stops;
		return std::any_of(stops.begin(), stops.end(), [&id](const std::string &line) { return line.compare(0, id.size() + 2, "[" + id + "]") == 0; });
	}
};

const GameEdition kEditions[] = { GameEdition::RotWK201, GameEdition::BFME2_106 };

template <class T>
T &moduleOf(Object *o)
{
	REQUIRE(o != nullptr);
	for (const std::unique_ptr<BehaviorModule> &m : o->modules())
	{
		if (T *typed = dynamic_cast<T *>(m.get()))
		{
			return *typed;
		}
	}
	FAIL("the object lacks the module");
	throw std::logic_error("the object lacks the module");
}

bool weaponFlag(const Object *o, int bit) { return ((o->getWeaponSetFlags()[(size_t)bit >> 5] >> (bit & 31)) & 1u) != 0; }

std::string primaryWeapon(const Object *o)
{
	const Weapon *w = o->getWeapons()->weaponInSlot(0);
	return w && w->getTemplate() ? w->getTemplate()->getName() : std::string();
}

template <class T>
std::uint32_t hashOf(const T &module)
{
	StateHasher h;
	module.crc(h);
	return h.value();
}

// the block an unported class wrote: its version, the update or behaviour module chain (4 or 3 versions; the update's next call frame), and an update shell's calls
std::vector<std::uint8_t> shellBlock(bool update, unsigned nextCallFrame = 7)
{
	XferSave s;
	XferVersion v{ 1, 1 };
	for (int i = 0; i < (update ? 5 : 4); ++i)
	{
		s.xferVersion(v);
	}
	if (update)
	{
		std::uint32_t next = nextCallFrame, calls = 3;
		s.xferUnsignedInt(&next);
		s.xferUnsignedInt(&calls);
	}
	return s.data();
}

template <class T>
void loadInto(T &module, const std::vector<std::uint8_t> &bytes)
{
	XferLoad loader(bytes);
	module.xfer(loader);
	CHECK(loader.atEnd());
}

template <class T>
std::vector<std::uint8_t> saveOf(T &module)
{
	XferSave saver;
	module.xfer(saver);
	return saver.data();
}
} // namespace

TEST_CASE("WeaponSetSpecialAbilityUpdate: the chosen weapon set from the unpacking until the duration after the trigger (RW 0x895B65 / 0x895B46 / 0x895BA9)")
{
	const std::string objects = soldier("One", ability("WeaponSetSpecialAbilityUpdate", "    WeaponsetEffectDuration = 2000\n    WhichWeaponSet = 1\n")) +
		soldier("Two", ability("WeaponSetSpecialAbilityUpdate", "    WeaponsetEffectDuration = 2000\n    WhichWeaponSet = 2\n    PreparationTime = 400\n")) +
		soldier("Neither", ability("WeaponSetSpecialAbilityUpdate", "    WeaponsetEffectDuration = 2000\n    WhichWeaponSet = 3\n"));
	for (const GameEdition edition : kEditions)
	{
		CAPTURE(std::string(gameEditionName(edition)));
		BatchWorld b(edition, objects);
		// the preparation (2 frames) comes on top of the unpacking: only the trigger's own expiry counts it
		const struct { const char *name; bool one, two; int framesToTrigger; } rows[] = { { "One", true, false, 5 }, { "Two", false, true, 7 }, { "Neither", false, false, 5 } };
		float x = 40.0f;
		for (const auto &row : rows)
		{
			CAPTURE(row.name);
			Object *o = b.world.unit(row.name, 'A', x, 40.0f);
			x += 40.0f;
			b.world.frames(3);
			WeaponSetSpecialAbilityUpdate &m = moduleOf<WeaponSetSpecialAbilityUpdate>(o);
			CHECK(m.allowsSpecialPowerUse());
			CHECK(primaryWeapon(o) == "SlowSword");

			m.initiateIntentToDoSpecialPower(b.power(), nullptr, o->getPosition(), 0, 0);
			const auto unpacking = [&m] { return m.effectExpiry() != 0; };
			REQUIRE(b.world.runUntil(unpacking, 20) == 1); // the first update after the order
			const unsigned unpackFrame = b.world.logic->getFrame();
			CHECK(m.effectExpiry() == unpackFrame + 10 + 5); // the duration and the unpack time
			CHECK(m.abilitiesTriggered() == 0u);
			CHECK(weaponFlag(o, 0x12) == row.one);
			CHECK(weaponFlag(o, 0x13) == row.two);
			CHECK(m.allowsSpecialPowerUse() == !(row.one || row.two));
			CHECK(primaryWeapon(o) == (row.one ? "BowWeapon" : "SlowSword"));

			CHECK(b.world.runUntil([&m] { return m.abilitiesTriggered() == 1u; }, 20) == row.framesToTrigger);
			const unsigned triggerFrame = b.world.logic->getFrame();
			CHECK(m.effectExpiry() == triggerFrame + 10);
			CHECK(m.isActive() == false);

			// the update runs the expiry on the first frame after it, though the ability is over
			CHECK(b.world.runUntil([&m] { return m.effectExpiry() == 0; }, 20) == 11);
			CHECK(weaponFlag(o, 0x12) == false);
			CHECK(weaponFlag(o, 0x13) == false);
			CHECK(m.allowsSpecialPowerUse());
			CHECK(primaryWeapon(o) == "SlowSword");
		}
	}
}

TEST_CASE("WeaponSetSpecialAbilityUpdate: saves its running effect; a save of the unported class loads idle")
{
	BatchWorld b(GameEdition::RotWK201, soldier("One", ability("WeaponSetSpecialAbilityUpdate", "    WeaponsetEffectDuration = 2000\n    WhichWeaponSet = 1\n")));
	Object *o = b.world.unit("One", 'A', 40.0f, 40.0f);
	WeaponSetSpecialAbilityUpdate &m = moduleOf<WeaponSetSpecialAbilityUpdate>(o);
	m.initiateIntentToDoSpecialPower(b.power(), nullptr, o->getPosition(), 0, 0);
	REQUIRE(b.reaches([&m] { return m.abilitiesTriggered() == 1u; }));
	const unsigned expiry = m.effectExpiry();
	const std::uint32_t hash = hashOf(m);
	const std::vector<std::uint8_t> saved = saveOf(m);

	b.world.frames(12);
	CHECK(m.effectExpiry() == 0u);
	loadInto(m, saved);
	CHECK(m.effectExpiry() == expiry);
	CHECK(hashOf(m) == hash);

	loadInto(m, shellBlock(true));
	CHECK(m.friend_getNextCallFrame() == 7u);
	CHECK(m.effectExpiry() == 0u);
	CHECK(m.abilitiesTriggered() == 0u);
	CHECK(m.isActive() == false);
}

TEST_CASE("ScaleWallSpecialAbilityUpdate: restarts the recharge even with a ChainedButton and is always usable (RW 0x8985BE / 0x9B501B)")
{
	const std::string objects = soldier("Climber", ability("ScaleWallSpecialAbilityUpdate", "    DelayAtFootOfWall = 1000\n    ChainedButton = Command_Next\n    RequiredConditions = MOUNTED\n")) +
		soldier("Plain", ability("HeroModeSpecialAbilityUpdate", "    ChainedButton = Command_Next\n    RequiredConditions = MOUNTED\n"));
	for (const GameEdition edition : kEditions)
	{
		CAPTURE(std::string(gameEditionName(edition)));
		BatchWorld b(edition, objects);
		Object *climber = b.world.unit("Climber", 'A', 40.0f, 40.0f);
		Object *plain = b.world.unit("Plain", 'A', 90.0f, 40.0f);
		b.world.frames(3);
		ScaleWallSpecialAbilityUpdate &m = moduleOf<ScaleWallSpecialAbilityUpdate>(climber);
		HeroModeSpecialAbilityUpdate &base = moduleOf<HeroModeSpecialAbilityUpdate>(plain);
		CHECK(dynamic_cast<const ScaleWallSpecialAbilityUpdateModuleData *>(m.abilityData())->m_delayAtFootOfWall == 5u);

		// a required condition the object lacks: the base refuses, this class does not
		CHECK(base.allowsSpecialPowerUse() == false);
		CHECK(m.allowsSpecialPowerUse());

		static const int mounted = Construction::modelConditionIndex("MOUNTED");
		climber->setModelConditionState(mounted, true);
		plain->setModelConditionState(mounted, true);
		const unsigned plainReady = moduleOf<SpecialPowerModule>(plain).getReadyFrame();
		m.initiateIntentToDoSpecialPower(b.power(), nullptr, climber->getPosition(), 0, 0);
		base.initiateIntentToDoSpecialPower(b.power(), nullptr, plain->getPosition(), 0, 0);
		REQUIRE(b.reaches([&] { return m.abilitiesTriggered() == 1u && base.abilitiesTriggered() == 1u; }));
		CHECK(moduleOf<SpecialPowerModule>(climber).getReadyFrame() == b.world.logic->getFrame() + 50);
		CHECK(moduleOf<SpecialPowerModule>(plain).getReadyFrame() == plainReady); // the base leaves the recharge to the chained button

		const std::uint32_t hash = hashOf(m);
		const std::vector<std::uint8_t> saved = saveOf(m);
		loadInto(m, shellBlock(true));
		CHECK(m.abilitiesTriggered() == 0u);
		loadInto(m, saved);
		CHECK(hashOf(m) == hash);
	}
}

TEST_CASE("GiveOrRestoreUpgradeSpecialPower: the flags toggle, and upgrades move only with a name to restore (RW 0x8D1617)")
{
	const std::string objects = soldier("Giver", ability("GiveOrRestoreUpgradeSpecialPower", "    CommandButton = Command_Any\n    UpgradeToGive = Upgrade_Give\n    FlagsUsedForToggle = SPECIAL_ONE WEAPONSET_TOGGLE_1\n"));
	for (const GameEdition edition : kEditions)
	{
		CAPTURE(std::string(gameEditionName(edition)));
		BatchWorld b(edition, objects);
		Object *o = b.world.unit("Giver", 'A', 40.0f, 40.0f);
		b.world.frames(3);
		GiveOrRestoreUpgradeSpecialPower &m = moduleOf<GiveOrRestoreUpgradeSpecialPower>(o);
		const auto cast = [&](unsigned count) {
			m.initiateIntentToDoSpecialPower(b.power(), nullptr, o->getPosition(), 0, 0);
			REQUIRE(b.reaches([&m, count] { return m.abilitiesTriggered() == count; }));
		};

		// as in retail, nothing to restore: the flags alone, and the set touches no model condition (TOGGLE_1's is 0x12D)
		cast(1);
		CHECK(m.isGiven());
		CHECK(weaponFlag(o, 0x12));
		CHECK(weaponFlag(o, 24));
		CHECK(primaryWeapon(o) == "BowWeapon");
		CHECK(o->testModelCondition(0x12D) == false);
		CHECK(o->hasUpgrade(b.upgradeNamed("Upgrade_Give")) == false);

		// the clear also drops the model conditions whose NUMBER is a flag of the mask (24), and leaves the others (25)
		o->setModelConditionState(24, true);
		o->setModelConditionState(25, true);
		cast(2);
		CHECK(m.isGiven() == false);
		CHECK(weaponFlag(o, 0x12) == false);
		CHECK(weaponFlag(o, 24) == false);
		CHECK(primaryWeapon(o) == "SlowSword");
		CHECK(o->testModelCondition(24) == false);
		CHECK(o->testModelCondition(25));
		CHECK(o->hasUpgrade(b.upgradeNamed("Upgrade_Restore")) == false);

		m.setUpgradeToRestoreForTest("none"); // "None" in any case is no name
		cast(3);
		CHECK(o->hasUpgrade(b.upgradeNamed("Upgrade_Give")) == false);
		cast(4);

		m.setUpgradeToRestoreForTest("Upgrade_Restore");
		cast(5);
		CHECK(o->hasUpgrade(b.upgradeNamed("Upgrade_Give")));
		CHECK(o->hasUpgrade(b.upgradeNamed("Upgrade_Restore")) == false);

		// the given byte and the name are in the hash and the save
		const std::uint32_t hash = hashOf(m);
		const std::vector<std::uint8_t> saved = saveOf(m);
		cast(6);
		CHECK(o->hasUpgrade(b.upgradeNamed("Upgrade_Restore")));
		CHECK(hashOf(m) != hash);
		loadInto(m, saved);
		CHECK(m.isGiven());
		CHECK(m.upgradeToRestore() == "Upgrade_Restore");
		CHECK(hashOf(m) == hash);
		loadInto(m, shellBlock(true));
		CHECK(m.isGiven() == false);
		CHECK(m.upgradeToRestore() == "");
	}
}

TEST_CASE("Object::setWeaponSetFlags: an object without weapons keeps the mask too (RW 0x68DECA / 0x6911B7)")
{
	BatchWorld b(GameEdition::RotWK201, building("Bare", ""));
	Object *o = b.world.unit("Bare", 'A', 60.0f, 60.0f);
	REQUIRE(o->getWeapons() == nullptr);
	WeaponConditionFlags mask{};
	mask[0] = (1u << 3) | (1u << 0x12);
	mask[2] = 1u << 1;
	o->setWeaponSetFlags(mask, true);
	CHECK(o->getWeaponSetFlags() == mask);
	WeaponConditionFlags part{};
	part[0] = 1u << 3;
	o->setWeaponSetFlags(part, false);
	mask[0] = 1u << 0x12;
	CHECK(o->getWeaponSetFlags() == mask);
}

TEST_CASE("EvacuateGarrisonSpecialPower: after the packing the object may enter anything and enters its target (RW 0x8D2124)")
{
	const std::string objects = soldier("Runner", ability("EvacuateGarrisonSpecialPower", "    StartAbilityRange = 1000\n")) +
		building("Tower", "  Behavior = GarrisonContain ModuleTag_Contain\n    ContainMax = 10\n    EnterSound = NoSound\n    ExitSound = NoSound\n  End\n");
	for (const GameEdition edition : kEditions)
	{
		CAPTURE(std::string(gameEditionName(edition)));
		BatchWorld b(edition, objects);
		Object *runner = b.world.unit("Runner", 'A', 100.0f, 100.0f);
		Object *tower = b.world.unit("Tower", 'A', 180.0f, 100.0f);
		b.world.frames(3);
		EvacuateGarrisonSpecialPower &m = moduleOf<EvacuateGarrisonSpecialPower>(runner);
		static const int canEnter = ObjectTemplateInfoBuilder::objectStatusIndex("CAN_ENTER_ANYTHING");
		REQUIRE(canEnter == 0x5D);

		m.initiateIntentToDoSpecialPower(b.power(), tower, nullptr, 0, 0);
		b.world.frames(3);
		CHECK(m.abilitiesTriggered() == 0u);
		CHECK(runner->testStatus((unsigned)canEnter) == false);
		REQUIRE(b.reaches([&m] { return m.abilitiesTriggered() == 1u; }));
		CHECK(m.isActive() == false);
		CHECK(runner->testStatus((unsigned)canEnter));
		CHECK(runner->getAIUpdateInterface()->currentStateId() == (unsigned)AI_MOVE_TO_POSITION_AND_ENTER); // AI command 0x42
		CHECK(b.reaches([tower] { return tower->getContain()->getContainCount() == 1u; }, 100));

		// without a target there is nowhere to go
		Object *other = b.world.unit("Runner", 'A', 100.0f, 200.0f);
		b.world.frames(2);
		EvacuateGarrisonSpecialPower &alone = moduleOf<EvacuateGarrisonSpecialPower>(other);
		alone.initiateIntentToDoSpecialPower(b.power(), nullptr, other->getPosition(), 0, 0);
		REQUIRE(b.reaches([&alone] { return alone.abilitiesTriggered() == 1u; }));
		CHECK(other->testStatus((unsigned)canEnter) == false);
		CHECK(other->getAIUpdateInterface()->isIdle());

		loadInto(alone, shellBlock(true));
		CHECK(alone.abilitiesTriggered() == 0u);
	}
}

TEST_CASE("DefectorSpecialPower: an ordinary cast at an object, nothing at a place, and nobody defects (RW 0x8C6C3B / 0x8851E4)")
{
	const std::string objects = building("Agency", "  Behavior = DefectorSpecialPower ModuleTag_Defector\n    SpecialPowerTemplate = TestPower\n    FatCursorRadius = 12.5\n  End\n") + building("House", "");
	for (const GameEdition edition : kEditions)
	{
		CAPTURE(std::string(gameEditionName(edition)));
		BatchWorld b(edition, objects);
		Object *agency = b.world.unit("Agency", 'A', 60.0f, 60.0f);
		Object *house = b.world.unit("House", 'B', 160.0f, 60.0f);
		b.world.frames(3);
		DefectorSpecialPower &m = moduleOf<DefectorSpecialPower>(agency);
		CHECK(dynamic_cast<const DefectorSpecialPowerModuleData *>(m.spData())->m_fatCursorRadius == 12.5f);

		m.doSpecialPowerAtLocation(*house->getPosition(), 0);
		m.doSpecialPowerAtObject(nullptr, 0);
		agency->setDisabled(DISABLED_PARALYZED, b.world.logic->getFrame() + 2);
		m.doSpecialPowerAtObject(house, 0x40000); // the ungated option does not pass this class's own test
		CHECK(m.initiates() == 0u);
		CHECK(m.triggers() == 0u);

		b.world.frames(4);
		REQUIRE(agency->getDisabledMask() == DISABLEDMASK_NONE);
		m.doSpecialPowerAtObject(house, 0);
		CHECK(m.initiates() == 1u);
		CHECK(m.triggers() == 1u);
		CHECK(m.getReadyFrame() == b.world.logic->getFrame() + 50);
		CHECK(house->getControllingPlayer() == b.world.playerOf('B'));

		const std::uint32_t hash = hashOf(m);
		const std::vector<std::uint8_t> saved = saveOf(m);
		loadInto(m, shellBlock(false));
		CHECK(m.triggers() == 0u);
		CHECK(m.getReadyFrame() == 0u);
		loadInto(m, saved);
		CHECK(hashOf(m) == hash);
	}
}

TEST_CASE("CashHackSpecialPower: the amount wanted, capped by the victim's money, moves between the players (RW 0x8C68D6 / 0x8C7393)")
{
	const std::string power = "    SpecialPowerTemplate = TestPower\n";
	const std::string objects = building("Hacker", "  Behavior = CashHackSpecialPower ModuleTag_Hack\n" + power +
			"    MoneyAmount = 300\n    UpgradeMoneyAmount = SCIENCE_BigHack 900\n    UpgradeMoneyAmount = SCIENCE_Hack 500\n  End\n") +
		building("Greedy", "  Behavior = CashHackSpecialPower ModuleTag_Hack\n" + power + "    MoneyAmount = -1\n  End\n") + building("House", "");
	for (const GameEdition edition : kEditions)
	{
		CAPTURE(std::string(gameEditionName(edition)));
		BatchWorld b(edition, objects);
		Object *hacker = b.world.unit("Hacker", 'A', 60.0f, 60.0f);
		Object *greedy = b.world.unit("Greedy", 'A', 60.0f, 160.0f);
		Object *house = b.world.unit("House", 'B', 160.0f, 60.0f);
		b.world.frames(3);
		CashHackSpecialPower &m = moduleOf<CashHackSpecialPower>(hacker);
		Player *alice = b.world.playerOf('A');
		Player *bob = b.world.playerOf('B');
		alice->getMoney()->deposit((std::uint32_t)(2000 - b.world.cash('A')));
		bob->getMoney()->deposit((std::uint32_t)(2000 - b.world.cash('B')));
		REQUIRE(b.world.cash('A') == 2000);
		REQUIRE(b.world.cash('B') == 2000);
		const std::uint32_t earned = alice->getScoreKeeper().moneyEarned(), spent = bob->getScoreKeeper().moneySpent();

		m.doSpecialPowerAtLocation(*house->getPosition(), 0);
		m.doSpecialPowerAtObject(nullptr, 0);
		hacker->setDisabled(DISABLED_PARALYZED, b.world.logic->getFrame() + 2);
		m.doSpecialPowerAtObject(house, 0);
		CHECK(m.triggers() == 0u);
		CHECK(b.world.cash('B') == 2000);
		CHECK(b.stopNoted("S-7784") == false);
		b.world.frames(4);

		m.doSpecialPowerAtObject(house, 0);
		CHECK(m.triggers() == 1u);
		CHECK(b.world.cash('A') == 2300);
		CHECK(b.world.cash('B') == 1700);
		CHECK(alice->getScoreKeeper().moneyEarned() == earned + 300);
		CHECK(bob->getScoreKeeper().moneySpent() == spent + 300);
		REQUIRE(b.world.logic->economy().incomeLog().empty() == false);
		CHECK(b.world.logic->economy().incomeLog().back().object == hacker->getID());
		CHECK(b.world.logic->economy().incomeLog().back().amount == 300);
		CHECK(b.stopNoted("S-7784"));

		// the first entry whose science the player has, in the order written; a paused power does not trigger, but takes the money all the same
		REQUIRE(alice->science().addScience(b.science("SCIENCE_Hack")));
		CHECK(m.findAmountToSteal() == 500);
		m.pauseCountdown(true);
		m.doSpecialPowerAtObject(house, 0);
		m.pauseCountdown(false);
		CHECK(m.triggers() == 1u);
		CHECK(b.world.cash('B') == 1200);
		REQUIRE(alice->science().addScience(b.science("SCIENCE_BigHack")));
		CHECK(m.findAmountToSteal() == 900);
		m.doSpecialPowerAtObject(house, 0);
		CHECK(b.world.cash('A') == 3700);
		CHECK(b.world.cash('B') == 300);

		// a negative amount is compared unsigned: everything goes; then there is nothing left to take
		moduleOf<CashHackSpecialPower>(greedy).doSpecialPowerAtObject(house, 0);
		CHECK(b.world.cash('A') == 4000);
		CHECK(b.world.cash('B') == 0);
		const unsigned long long payments = b.world.logic->economy().incomePayments();
		m.doSpecialPowerAtObject(house, 0);
		CHECK(b.world.cash('A') == 4000);
		CHECK(b.world.logic->economy().incomePayments() == payments);

		const std::uint32_t hash = hashOf(m);
		const std::vector<std::uint8_t> saved = saveOf(m);
		loadInto(m, shellBlock(false));
		CHECK(m.triggers() == 0u);
		loadInto(m, saved);
		CHECK(hashOf(m) == hash);
	}
}

namespace
{
// a module that does wait for a delayed upgrade (no retail class hands the interface out)
class WaitingModule : public BehaviorModule, public DelayedUpgradeUpdateInterface
{
public:
	OBFME_MODULE_XFER(WaitingModule)
	WaitingModule(Thing *thing, const ModuleData *data)
		: BehaviorModule(thing, data)
	{
	}
	DelayedUpgradeUpdateInterface *getDelayedUpgradeUpdateInterface() override { return this; }
	bool isTriggeredBy(const UpgradeMaskType &mask) const override
	{
		m_asked = mask;
		return m_accepts;
	}
	void setDelay(unsigned frames) override { m_delays.push_back(frames); }

	mutable UpgradeMaskType m_asked;
	bool m_accepts = true;
	std::vector<unsigned> m_delays;
};

void WaitingModule::xfer(Xfer &x) { xferBehaviorModule(x); }
} // namespace

TEST_CASE("DelayedUpgrade: every module that hands out the interface and accepts the mask gets the delay (RW 0x8B7E34)")
{
	const std::string objects = building("Works", upgrade("DelayedUpgrade", "    DelayTime = 3000\n") + "  Behavior = DelayedWeaponSetUpgradeUpdate ModuleTag_A\n  End\n  Behavior = DelayedWeaponSetUpgradeUpdate ModuleTag_B\n  End\n");
	for (const GameEdition edition : kEditions)
	{
		CAPTURE(std::string(gameEditionName(edition)));
		BatchWorld b(edition, objects);
		b.world.w.modules.bindModuleProc("DelayedWeaponSetUpgradeUpdate", MODULETYPE_BEHAVIOR,
			[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> { return std::make_unique<WaitingModule>(thing, data); });
		Object *o = b.world.unit("Works", 'A', 60.0f, 60.0f);
		std::vector<WaitingModule *> waiting;
		for (const std::unique_ptr<BehaviorModule> &m : o->modules())
		{
			if (WaitingModule *w = dynamic_cast<WaitingModule *>(m.get()))
			{
				waiting.push_back(w);
			}
		}
		REQUIRE(waiting.size() == 2u);
		waiting[0]->m_accepts = false;
		DelayedUpgrade &m = moduleOf<DelayedUpgrade>(o);
		b.giveTest(o);
		CHECK(m.isAlreadyUpgraded());
		CHECK(waiting[0]->m_asked.words == m.muxData()->m_activationMask.words);
		CHECK(waiting[0]->m_delays.empty());
		CHECK(waiting[1]->m_delays == std::vector<unsigned>{ 15u });

		// a save of the unported class: the upgrade the object holds runs once everything has loaded
		loadInto(m, shellBlock(false));
		CHECK(m.isAlreadyUpgraded() == false);
		m.finishShellLoad();
		CHECK(m.isAlreadyUpgraded());
		CHECK(waiting[1]->m_delays == std::vector<unsigned>{ 15u, 15u });
		const std::vector<std::uint8_t> saved = saveOf(m);
		m.setUpgradeExecuted(false);
		loadInto(m, saved);
		CHECK(m.isAlreadyUpgraded());
	}
}

TEST_CASE("DelayedWeaponSetUpgradeUpdate: awake every frame, refuses every trigger and is not handed to DelayedUpgrade (RW 0x490AC4 / 0x7FEAC1)")
{
	const std::string objects = building("Works", upgrade("DelayedUpgrade", "    DelayTime = 3000\n") + "  Behavior = DelayedWeaponSetUpgradeUpdate ModuleTag_A\n  End\n");
	for (const GameEdition edition : kEditions)
	{
		CAPTURE(std::string(gameEditionName(edition)));
		BatchWorld b(edition, objects);
		Object *o = b.world.unit("Works", 'A', 60.0f, 60.0f);
		b.world.frames(2);
		DelayedWeaponSetUpgradeUpdate &m = moduleOf<DelayedWeaponSetUpgradeUpdate>(o);
		CHECK(m.update() == UPDATE_SLEEP_NONE);
		const UnsignedInt next = m.friend_getNextCallFrame();
		b.world.frames(1);
		CHECK(m.friend_getNextCallFrame() == next + 1);
		CHECK(m.getDelayedUpgradeUpdateInterface() == nullptr);
		UpgradeMaskType every;
		every.words.fill(0xFFFFFFFFu);
		CHECK(m.isTriggeredBy(every) == false);
		const WeaponConditionFlags flags = o->getWeaponSetFlags();
		b.giveTest(o);
		b.world.frames(20);
		CHECK(moduleOf<DelayedUpgrade>(o).isAlreadyUpgraded());
		CHECK(o->getWeaponSetFlags() == flags);

		const std::vector<std::uint8_t> saved = saveOf(m);
		const UnsignedInt savedNext = m.friend_getNextCallFrame();
		const std::uint32_t savedHash = hashOf(m);
		StateHasher expected;
		m.UpdateModule::crc(expected);
		CHECK(savedHash == expected.value());
		loadInto(m, shellBlock(true, 9));
		CHECK(m.friend_getNextCallFrame() == 9u);
		CHECK(hashOf(m) != savedHash);
		loadInto(m, saved);
		CHECK(m.friend_getNextCallFrame() == savedNext);
		CHECK(hashOf(m) == savedHash);
	}
}

TEST_CASE("GarrisonUpgrade: opens a garrison that is not Enabled, and closes it again (RW 0x8B9A13 / 0x8B9A8C)")
{
	const std::string contain = "    ContainMax = 10\n    EnterSound = NoSound\n    ExitSound = NoSound\n";
	const std::string foundation = "  Behavior = FoundationAIUpdate ModuleTag_Foundation\n  End\n", member = "  Behavior = CastleMemberBehavior ModuleTag_CM\n  End\n",
			  ai = "  Behavior = AIUpdateInterface ModuleTag_AI\n  End\n";
	const std::string objects = building("Closed", "  Behavior = GarrisonContain ModuleTag_Contain\n    Enabled = No\n" + contain + "  End\n" + upgrade("GarrisonUpgrade")) +
		building("Open", "  Behavior = GarrisonContain ModuleTag_Contain\n" + contain + "  End\n" + upgrade("GarrisonUpgrade")) +
		building("Bunker", "  Behavior = TunnelContain ModuleTag_Contain\n    Enabled = No\n" + contain + "  End\n" + upgrade("GarrisonUpgrade")) +
		building("Plot", foundation + member + ai + upgrade("GarrisonUpgrade")) + building("LoosePlot", foundation + ai + upgrade("GarrisonUpgrade")) +
		building("PlainPlot", foundation + member + upgrade("GarrisonUpgrade")) + soldier("Guard", "");
	for (const GameEdition edition : kEditions)
	{
		CAPTURE(std::string(gameEditionName(edition)));
		BatchWorld b(edition, objects);
		static const int garrison = Construction::modelConditionIndex("UPGRADE_GARRISON");
		REQUIRE(garrison == 0x107);
		Object *closed = b.world.unit("Closed", 'A', 60.0f, 60.0f);
		Object *open = b.world.unit("Open", 'A', 160.0f, 60.0f);
		Object *bunker = b.world.unit("Bunker", 'A', 260.0f, 60.0f);
		Object *guard = b.world.unit("Guard", 'A', 110.0f, 160.0f);
		b.world.frames(3);
		OpenContain &hall = moduleOf<OpenContain>(closed);
		CHECK(hall.isEnabled() == false);
		CHECK(hall.isValidContainerFor(*guard, true, false) == false);

		b.giveTest(closed);
		CHECK(hall.isEnabled());
		CHECK(hall.isValidContainerFor(*guard, true, false));
		CHECK(closed->testModelCondition(garrison));
		// the upgrade taken back: to the data's Enabled, which is Yes for the other building
		closed->removeUpgrade(b.upgradeNamed("Upgrade_Test"));
		CHECK(hall.isEnabled() == false);
		CHECK(closed->testModelCondition(garrison) == false);
		CHECK(moduleOf<GarrisonUpgrade>(closed).isAlreadyUpgraded() == false);
		b.giveTest(open);
		open->removeUpgrade(b.upgradeNamed("Upgrade_Test"));
		CHECK(moduleOf<OpenContain>(open).isEnabled());

		// a contain that is no garrison is left alone
		b.giveTest(bunker);
		CHECK(moduleOf<GarrisonUpgrade>(bunker).isAlreadyUpgraded());
		CHECK(moduleOf<OpenContain>(bunker).isEnabled() == false);
		CHECK(bunker->testModelCondition(garrison) == false);

		// a foundation with an AI takes the object itself as its occupant, 0 at the removal; one that can keep none says so
		Object *plot = b.world.unit("Plot", 'A', 60.0f, 260.0f);
		CastleMemberBehavior &onPlot = moduleOf<CastleMemberBehavior>(plot);
		b.giveTest(plot);
		CHECK(onPlot.occupantId() == plot->getID());
		plot->removeUpgrade(b.upgradeNamed("Upgrade_Test"));
		CHECK(onPlot.occupantId() == (ObjectID)INVALID_ID);
		// FoundationAIUpdate is no AI (its slot 0x4C answers null): without one the foundation is not asked
		Object *plain = b.world.unit("PlainPlot", 'A', 260.0f, 260.0f);
		b.giveTest(plain);
		CHECK(moduleOf<GarrisonUpgrade>(plain).isAlreadyUpgraded());
		CHECK(moduleOf<CastleMemberBehavior>(plain).occupantId() == (ObjectID)INVALID_ID);
		CHECK(b.stopNoted("S-4855") == false);
		b.giveTest(b.world.unit("LoosePlot", 'A', 160.0f, 260.0f));
		CHECK(b.stopNoted("S-4855"));

		// a save of the unported class: the held upgrade opens the garrison after the load
		GarrisonUpgrade &m = moduleOf<GarrisonUpgrade>(closed);
		b.giveTest(closed);
		const std::vector<std::uint8_t> saved = saveOf(m);
		hall.resetContainEnabled();
		loadInto(m, shellBlock(false));
		CHECK(m.isAlreadyUpgraded() == false);
		m.finishShellLoad();
		CHECK(m.isAlreadyUpgraded());
		CHECK(hall.isEnabled());
		m.setUpgradeExecuted(false);
		loadInto(m, saved);
		CHECK(m.isAlreadyUpgraded());
	}
}

TEST_CASE("RadarUpgrade: the player has the radar while the object lives, is not disabled and is the player's (RW 0x8B8A1D / 0x8B8969 / 0x8B89B6 / 0x68BF75)")
{
	const std::string objects = building("Radar", upgrade("RadarUpgrade")) + building("Shielded", upgrade("RadarUpgrade", "    DisableProof = Yes\n")) +
		building("Dish", upgrade("RadarUpgrade") + "  Behavior = RadarUpdate ModuleTag_Dish\n    RadarExtendTime = 1000\n  End\n");
	for (const GameEdition edition : kEditions)
	{
		CAPTURE(std::string(gameEditionName(edition)));
		BatchWorld b(edition, objects);
		Player *alice = b.world.playerOf('A');
		Player *bob = b.world.playerOf('B');
		const auto counts = [](const Player *p) { return std::vector<int>{ p->radarCount(), p->disableProofRadarCount() }; };
		Object *radar = b.world.unit("Radar", 'A', 60.0f, 60.0f);
		Object *shielded = b.world.unit("Shielded", 'A', 160.0f, 60.0f);
		b.world.frames(3);
		CHECK(alice->hasRadar() == false);

		// neither being disabled nor captured moves a radar that was never given
		radar->setDisabled(DISABLED_PARALYZED, b.world.logic->getFrame() + 2);
		b.world.frames(4);
		CHECK(counts(alice) == std::vector<int>{ 0, 0 });

		b.giveTest(radar);
		CHECK(alice->hasRadar());
		CHECK(counts(alice) == std::vector<int>{ 1, 0 });
		b.giveTest(shielded);
		CHECK(counts(alice) == std::vector<int>{ 2, 1 });
		CHECK(b.stopNoted("S-7783") == false);

		// two disabled types, one after the other: gone at the first, back at the end of the last
		const UnsignedInt now = b.world.logic->getFrame();
		shielded->setDisabled(DISABLED_PARALYZED, now + 3);
		CHECK(counts(alice) == std::vector<int>{ 1, 0 });
		shielded->setDisabled(DISABLED_EMP, now + 6);
		CHECK(counts(alice) == std::vector<int>{ 1, 0 });
		shielded->clearDisabled(DISABLED_PARALYZED);
		CHECK(counts(alice) == std::vector<int>{ 1, 0 });
		// captured while disabled: nothing moves now, and the new player gets it when the object works again
		shielded->setTeam(b.world.teamB());
		CHECK(counts(alice) == std::vector<int>{ 1, 0 });
		CHECK(counts(bob) == std::vector<int>{ 0, 0 });
		b.world.frames(8);
		REQUIRE(shielded->getDisabledMask() == DISABLEDMASK_NONE);
		CHECK(counts(bob) == std::vector<int>{ 1, 1 });
		// captured while it works
		shielded->setTeam(b.world.teamA());
		CHECK(counts(bob) == std::vector<int>{ 0, 0 });
		CHECK(counts(alice) == std::vector<int>{ 2, 1 });
		CHECK(moduleOf<RadarUpgrade>(shielded).isAlreadyUpgraded());

		// retail counts twice when two types end on one frame: the second is cleared from inside the first (RW 0x69261D), and both see the edge
		const UnsignedInt both = b.world.logic->getFrame() + 2;
		radar->setDisabled(DISABLED_PARALYZED, both);
		radar->setDisabled(DISABLED_EMP, both);
		CHECK(counts(alice) == std::vector<int>{ 1, 1 });
		b.world.frames(4);
		REQUIRE(radar->getDisabledMask() == DISABLEDMASK_NONE);
		CHECK(counts(alice) == std::vector<int>{ 3, 1 });

		// a destroyed object takes its radar with it; an upgrade that was taken back leaves it with the player
		b.world.logic->destroyObject(radar);
		b.world.frames(2);
		CHECK(counts(alice) == std::vector<int>{ 2, 1 });
		shielded->removeUpgrade(b.upgradeNamed("Upgrade_Test"));
		CHECK(moduleOf<RadarUpgrade>(shielded).isAlreadyUpgraded() == false);
		b.world.logic->destroyObject(shielded);
		b.world.frames(2);
		CHECK(counts(alice) == std::vector<int>{ 2, 1 });

		b.giveTest(b.world.unit("Dish", 'B', 260.0f, 60.0f));
		CHECK(counts(bob) == std::vector<int>{ 1, 0 });
		CHECK(b.stopNoted("S-7783"));
	}
}

TEST_CASE("RadarUpgrade: the player's counts are hashed and saved only when there are any; an old save gives the radar of a held upgrade")
{
	BatchWorld b(GameEdition::RotWK201, building("Radar", upgrade("RadarUpgrade", "    DisableProof = Yes\n")));
	Player *alice = b.world.playerOf('A');
	const auto hash = [alice] {
		StateHasher h;
		alice->crc(h);
		return h.value();
	};
	const auto save = [&] {
		XferSave s;
		alice->xfer(s, b.world.teams);
		return s.data();
	};
	const std::uint32_t without = hash();
	const std::vector<std::uint8_t> before = save();
	CHECK((int)before[0] == 2); // the version of a player without any later state

	CHECK(alice->addRadar(true));
	CHECK(alice->addRadar(false) == false); // no edge: there is one already
	CHECK(hash() != without);
	const std::uint32_t with = hash();
	const std::vector<std::uint8_t> after = save();
	CHECK((int)after[0] == 7);
	CHECK(alice->removeRadar(false) == false);
	CHECK(alice->removeRadar(true));
	CHECK(hash() == without);
	CHECK(save() == before);

	const auto load = [&](const std::vector<std::uint8_t> &bytes) {
		XferLoad l(bytes);
		alice->xfer(l, b.world.teams);
		CHECK(l.atEnd());
	};
	load(after);
	CHECK(alice->radarCount() == 2);
	CHECK(alice->disableProofRadarCount() == 1);
	CHECK(hash() == with);
	load(before);
	CHECK(alice->hasRadar() == false);
	CHECK(hash() == without);

	Object *o = b.world.unit("Radar", 'A', 60.0f, 60.0f);
	RadarUpgrade &m = moduleOf<RadarUpgrade>(o);
	b.giveTest(o);
	REQUIRE(alice->radarCount() == 1);
	load(before); // the player of a save made before the port
	loadInto(m, shellBlock(false));
	CHECK(m.isAlreadyUpgraded() == false);
	m.finishShellLoad();
	CHECK(m.isAlreadyUpgraded());
	CHECK(alice->radarCount() == 1);
	CHECK(alice->disableProofRadarCount() == 1);
	const std::vector<std::uint8_t> saved = saveOf(m);
	m.setUpgradeExecuted(false);
	loadInto(m, saved);
	CHECK(m.isAlreadyUpgraded());
	CHECK(alice->radarCount() == 1); // the load itself gives nothing
}
