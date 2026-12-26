// OpenBFME unit tests: the bonus categories an aura or a statue cancels (RW 0x89F2BD / 0x887CD5 -> 0x804FCC) and the heals that do not stack
// (NonStackable: the body's last heal frame, RW 0x855777 / 0x887C1A), in a synthetic world. A logic frame is 200 ms.

#include "doctest.h"

#include "ProdTestUtil.h"

#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/AttributeModifiers.h"
#include "GameLogic/Damage.h"
#include "GameLogic/Module/ActiveBody.h"
#include "GameLogic/Module/AreaScanModules.h"
#include "GameLogic/Module/HeroModules.h"
#include "GameLogic/Object/AttributeModifierPool.h"

using namespace prodtest;

namespace
{
const char kLists[] =
	"ModifierList TestLeadership\n"
	"  Category = LEADERSHIP\n"
	"  Duration = 60000\n"
	"  Modifier = DAMAGE_MULT 150%\n"
	"End\n"
	"ModifierList TestSpell\n"
	"  Category = SPELL\n"
	"  Duration = 60000\n"
	"  Modifier = DAMAGE_MULT 200%\n"
	"End\n"
	"ModifierList TestDread\n"
	"  Category = DEBUFF\n"
	"  Duration = 1000\n"
	"  Modifier = ARMOR -10%\n"
	"End\n"
	"ModifierList TestStatueBonus\n"
	"  Category = LEADERSHIP\n"
	"  Duration = 60000\n"
	"  Modifier = DAMAGE_MULT 110%\n"
	"End\n";

const char kObjects[] =
	"Object Soldier\n"
	"  KindOf = SELECTABLE INFANTRY\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 1000\n"
	"  End\n"
	"  Behavior = AttributeModifierPoolUpdate ModuleTag_Pool\n"
	"  End\n"
	"End\n"
	"Object Rider\n"
	"  KindOf = SELECTABLE CAVALRY\n"
	"  Behavior = AttributeModifierAuraUpdate ModuleTag_Dread\n"
	"    StartsActive = Yes\n"
	"    BonusName = TestDread\n"
	"    RefreshDelay = 2000\n"
	"    Range = 200\n"
	"    TargetEnemy = Yes\n"
	"    AntiCategory = LEADERSHIP BUFF\n"
	"  End\n"
	"End\n"
	"Object Statue\n"
	"  KindOf = SELECTABLE STRUCTURE\n"
	"  Behavior = PassiveAreaEffectBehavior ModuleTag_Statue\n"
	"    EffectRadius = 200\n"
	"    PingDelay = 2000\n"
	"    ModifierName = TestStatueBonus\n"
	"    AntiCategories = BUFF\n"
	"    AllowFilter = ANY +INFANTRY\n"
	"  End\n"
	"End\n"
	"Object Well\n"
	"  KindOf = SELECTABLE STRUCTURE\n"
	"  Behavior = PassiveAreaEffectBehavior ModuleTag_Well\n"
	"    EffectRadius = 200\n"
	"    PingDelay = 2000\n"
	"    HealPercentPerSecond = 1%\n"
	"    AllowFilter = ANY +INFANTRY\n"
	"    NonStackable = Yes\n"
	"  End\n"
	"End\n"
	"Object StackingWell\n"
	"  KindOf = SELECTABLE STRUCTURE\n"
	"  Behavior = PassiveAreaEffectBehavior ModuleTag_Well\n"
	"    EffectRadius = 200\n"
	"    PingDelay = 2000\n"
	"    HealPercentPerSecond = 1%\n"
	"    AllowFilter = ANY +INFANTRY\n"
	"  End\n"
	"End\n"
	"Object Healer\n"
	"  KindOf = SELECTABLE INFANTRY\n"
	"  Behavior = AutoHealBehavior ModuleTag_Heal\n"
	"    StartsActive = Yes\n"
	"    HealingAmount = 10\n"
	"    HealingDelay = 2000\n"
	"    Radius = 200\n"
	"    KindOf = INFANTRY\n"
	"    NonStackable = Yes\n"
	"  End\n"
	"End\n";

struct AuraWorld : ProdWorld
{
	AttributeModifierStore modifiers;
	AttributeModifierStore *saved = TheAttributeModifierStore;
	AuraWorld()
	{
		logic->settings().bodyThresholdsLoaded = true;
		logic->settings().unitDamagedThreshold = 0.7f;
		logic->settings().unitReallyDamagedThreshold = 0.35f;
		modifiers.registerBlock(w.fx.env.blocks);
		TheAttributeModifierStore = &modifiers;
		load(kLists);
		load(kObjects);
	}
	~AuraWorld() { TheAttributeModifierStore = saved; }
	Object *at(const char *name, const char *owner, float x)
	{
		Object *o = make(name, teamOf(owner));
		REQUIRE(o);
		const Coord3D p = { x, 0.0f, 0.0f };
		o->setPosition(&p);
		return o;
	}
	static AttributeModifierPool &pool(Object *o)
	{
		AttributeModifierPool *p = dynamic_cast<AttributeModifierPool *>(o->findModule("AttributeModifierPoolUpdate"));
		REQUIRE(p);
		return *p;
	}
	static ActiveBody &body(Object *o)
	{
		ActiveBody *b = dynamic_cast<ActiveBody *>(o->getBodyModule());
		REQUIRE(b);
		return *b;
	}
	static float damage(Object *o)
	{
		float mult = 1.0f;
		o->attributeModifierProduct(ATTRIBUTE_DAMAGE_MULT, nullptr, true, mult);
		return mult;
	}
	static int category(const char *name)
	{
		for (int i = 0; TheAntiCategoryNames[i]; ++i)
		{
			if (std::string(TheAntiCategoryNames[i]) == name)
			{
				return i;
			}
		}
		return -1;
	}
	// a wound that is not a damage record: the well's "not damaged within 4 seconds" is another rule
	static void wound(Object *o) { body(o).friend_setHealthRaw(500.0f); }
};
} // namespace

TEST_CASE("aura cancel: an enemy aura's AntiCategory switches off the leadership of the units in its range for its bonus's Duration, not their spells (RW 0x89F2BD)")
{
	AuraWorld f;
	f.frames(1); // at frame 0 every category still counts as disabled (`frame <= 0`, RW 0x804D6F)
	Object *near = f.at("Soldier", "Alice", 100.0f);
	Object *far = f.at("Soldier", "Alice", 900.0f);
	Object *spelled = f.at("Soldier", "Alice", 120.0f);
	near->addAttributeModifier("TestLeadership", -1);
	far->addAttributeModifier("TestLeadership", -1);
	spelled->addAttributeModifier("TestSpell", -1);
	CHECK(AuraWorld::damage(near) == 1.5f);
	Object *rider = f.at("Rider", "Bob", 0.0f);
	AttributeModifierAuraUpdate *aura = dynamic_cast<AttributeModifierAuraUpdate *>(rider->findModule("AttributeModifierAuraUpdate"));
	REQUIRE(aura);
	UnsignedInt pulse = 0;
	for (int i = 0; i < 5 && !pulse; ++i)
	{
		f.frames(1);
		pulse = aura->pulses() == 1 ? f.logic->getFrame() : 0;
	}
	REQUIRE(aura->pulses() == 1);
	CHECK(aura->categoryDisables() == 2);
	const int leadership = AuraWorld::category("LEADERSHIP"), buff = AuraWorld::category("BUFF"), spell = AuraWorld::category("SPELL");
	const unsigned until = AuraWorld::pool(near).categoryDisabledUntil(leadership);
	CHECK(until == pulse + 5u); // Duration 1000 ms = 5 frames after the pulse's frame
	CHECK(AuraWorld::pool(near).categoryDisabledUntil(buff) == until);
	CHECK(AuraWorld::pool(near).categoryDisabledUntil(spell) == 0u);
	CHECK(AuraWorld::pool(near).hasList("TestLeadership")); // the entry stays, its effect is off
	CHECK(AuraWorld::damage(near) == 1.0f);
	CHECK(AuraWorld::damage(far) == 1.5f);
	CHECK(AuraWorld::damage(spelled) == 2.0f);
	// the rider gone: the leadership is back once the Duration has passed (`frame <= disabled until`, RW 0x804D6F)
	f.logic->destroyObject(rider);
	while (f.logic->getFrame() <= until)
	{
		CHECK(AuraWorld::damage(near) == 1.0f);
		f.frames(1);
	}
	CHECK(AuraWorld::damage(near) == 1.5f);
}

TEST_CASE("aura cancel: a statue switches off its AntiCategories until PingDelay after the pulse; its own leadership bonus stands (RW 0x887CD5)")
{
	AuraWorld f;
	f.frames(1);
	Object *man = f.at("Soldier", "Alice", 100.0f);
	Object *statue = f.at("Statue", "Alice", 0.0f);
	PassiveAreaEffectBehavior *p = dynamic_cast<PassiveAreaEffectBehavior *>(statue->findModule("PassiveAreaEffectBehavior"));
	REQUIRE(p);
	for (int i = 0; i < 25 && p->modifiersApplied() == 0; ++i)
	{
		f.frames(1);
	}
	REQUIRE(p->modifiersApplied() == 1);
	const unsigned until = AuraWorld::pool(man).categoryDisabledUntil(AuraWorld::category("BUFF"));
	CHECK(until == f.logic->getFrame() + 10u); // 2000 ms = 10 frames from the pulse's frame
	CHECK(AuraWorld::pool(man).categoryDisabledUntil(AuraWorld::category("LEADERSHIP")) == 0u);
	CHECK(AuraWorld::damage(man) == 1.1f);
}

TEST_CASE("nonstackable heal: a well skips a unit any healer healed within PingDelay; a well without the flag heals it (RW 0x887C1A)")
{
	for (const bool stacks : { false, true })
	{
		CAPTURE(stacks);
		AuraWorld f;
		f.frames(20); // past the first frames, where "never" (-1) + the delay is still ahead
		Object *man = f.at("Soldier", "Alice", 100.0f);
		AuraWorld::wound(man);
		CHECK(AuraWorld::body(man).lastHealFrame() == 0xFFFFFFFFu);
		man->attemptHealing(10.0f, man); // its own regeneration: no claim on the unit (RW 0x690532)
		CHECK(AuraWorld::body(man).lastHealFrame() == f.logic->getFrame());
		CHECK(AuraWorld::body(man).getHealth() == 510.0f);
		Object *well = f.at(stacks ? "StackingWell" : "Well", "Alice", 0.0f);
		PassiveAreaEffectBehavior *p = dynamic_cast<PassiveAreaEffectBehavior *>(well->findModule("PassiveAreaEffectBehavior"));
		REQUIRE(p);
		f.frames(3);
		CHECK(p->heals() == (stacks ? 1u : 0u));
		// nobody else heals: the next two pulses (every 10 frames) do, 1000 * (1% / 5) * 10 = 20 each
		f.frames(20);
		CHECK(p->heals() == (stacks ? 3u : 2u));
		CHECK(AuraWorld::body(man).getHealth() == (stacks ? 570.0f : 550.0f));
	}
}

TEST_CASE("nonstackable heal: an AutoHealBehavior skips a unit healed within its HealingDelay (RW 0x855777)")
{
	AuraWorld f;
	f.frames(20);
	Object *man = f.at("Soldier", "Alice", 100.0f);
	Object *healer = f.at("Healer", "Alice", 0.0f);
	AutoHealBehavior *heal = dynamic_cast<AutoHealBehavior *>(healer->findModule("AutoHealBehavior"));
	REQUIRE(heal);
	AuraWorld::wound(man);
	for (int i = 0; i < 30; ++i)
	{
		man->attemptHealing(1.0f, man); // healed every frame by itself
		f.frames(1);
	}
	CHECK(heal->heals() == 0u);
	CHECK(AuraWorld::body(man).getHealth() == 530.0f);
	// alone again: one heal every HealingDelay (10 frames)
	f.frames(30);
	CHECK(heal->heals() == 2u);
	CHECK(AuraWorld::body(man).getHealth() == 550.0f);
}

TEST_CASE("last heal frame: hashed only once a healing set it; saved in version 5, a version 4 save loads as never healed")
{
	AuraWorld f;
	f.frames(3);
	Object *a = f.at("Soldier", "Alice", 100.0f);
	Object *b = f.at("Soldier", "Alice", 200.0f);
	Object *c = f.at("Soldier", "Alice", 300.0f);
	StateHasher before, after;
	AuraWorld::body(a).crc(before);
	a->attemptHealing(10.0f, a); // at full health: the frame is set all the same (RW 0x8C30BA)
	AuraWorld::body(a).crc(after);
	CHECK(before.value() != after.value());
	CHECK(AuraWorld::body(a).getHealth() == 1000.0f);
	XferSave saved;
	AuraWorld::body(a).xfer(saved);
	XferLoad load(saved.data());
	AuraWorld::body(b).xfer(load);
	REQUIRE(load.atEnd());
	CHECK(AuraWorld::body(b).lastHealFrame() == f.logic->getFrame());
	std::vector<std::uint8_t> v4 = saved.data();
	v4[0] = 4;
	v4.resize(v4.size() - 4);
	c->attemptHealing(10.0f, c);
	XferLoad old(v4);
	AuraWorld::body(c).xfer(old);
	REQUIRE(old.atEnd());
	CHECK(AuraWorld::body(c).lastHealFrame() == 0xFFFFFFFFu);
}
