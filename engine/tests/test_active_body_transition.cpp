// OpenBFME. ActiveBody's damage state transition time (RW 0x8C43C3 .. 0x8C441D): a hit that enters DAMAGED with EnteringDamagedTransitionTime, or
// REALLYDAMAGED with EnteringReallyDamagedTransitionTime, above 0 disables the object as TEMPORARILY_BUSY until now + that time (setDisabledUntil
// RW 0x6907F1). Synthetic data (combattest::CombatWorld), no retail files; the binary facts are read from the image when RW_GAME_DAT is set.
#include "doctest.h"
#include "CombatTestUtil.h"
#include "PeImage.h"
#include "RetailTestMount.h"

#include "GameLogic/Module/ActiveBody.h"

#include <string>

using namespace combattest;
using retailtest::PeImage;

namespace
{
// 5 logic frames a second (parseDurationUnsignedInt): 6000 ms (the retail mine's value) is 30 frames, 500 ms is 2.5, rounded up to 3
const char *kTransitionObjects = "Object AbtDamaged\n"
								 "  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n    MaxHealthDamaged = 75\n    MaxHealthReallyDamaged = 50\n"
								 "    EnteringDamagedTransitionTime = 6000\n  End\n"
								 "  Geometry = CYLINDER\n  GeometryMajorRadius = 10\n  GeometryHeight = 10\n"
								 "End\n"
								 "Object AbtReally\n"
								 "  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n    MaxHealthDamaged = 75\n    MaxHealthReallyDamaged = 50\n"
								 "    EnteringReallyDamagedTransitionTime = 500\n  End\n"
								 "  Geometry = CYLINDER\n  GeometryMajorRadius = 10\n  GeometryHeight = 10\n"
								 "End\n"
								 "Object AbtNone\n"
								 "  Body = ActiveBody ModuleTag_Body\n    MaxHealth = 100\n    MaxHealthDamaged = 75\n    MaxHealthReallyDamaged = 50\n  End\n"
								 "  Geometry = CYLINDER\n  GeometryMajorRadius = 10\n  GeometryHeight = 10\n"
								 "End\n";

DamageInfo hit(float amount)
{
	DamageInfo d;
	d.m_input.m_amount = amount;
	d.m_input.m_damageType = DAMAGE_FLAME;
	return d;
}

bool busy(const Object *o)
{
	return o->isDisabledByType(DISABLED_TEMPORARILY_BUSY);
}

// the logic frames run until the object is no longer busy (at most `limit`)
int framesUntilFree(CombatWorld &w, const Object *o, int limit)
{
	int n = 0;
	while (busy(o) && n < limit)
	{
		w.frames(1);
		++n;
	}
	return n;
}
} // namespace

TEST_CASE("active body transition: entering DAMAGED with EnteringDamagedTransitionTime makes the object TEMPORARILY_BUSY for that time")
{
	CombatWorld w(kTransitionObjects);
	Object *o = w.unit("AbtDamaged", 'B', 400, 300);
	REQUIRE(o != nullptr);
	CHECK_FALSE(busy(o));
	DamageInfo first = hit(30.0f); // 100 -> 70: DAMAGED
	o->attemptDamage(first);
	REQUIRE(o->getBodyModule()->getDamageState() == BODY_DAMAGED);
	CHECK(busy(o));
	CHECK(o->getDisabledMask() == (1u << DISABLED_TEMPORARILY_BUSY)); // nothing else
	// setDisabledUntil(8, now + 30): checkDisabledStatus clears it in the logic frame whose number reaches the expiry
	CHECK(framesUntilFree(w, o, 100) == 30);
}

TEST_CASE("active body transition: a hit that stays in the state, or a state without a time, sets nothing")
{
	CombatWorld w(kTransitionObjects);
	Object *o = w.unit("AbtDamaged", 'B', 400, 300);
	REQUIRE(o != nullptr);
	DamageInfo first = hit(30.0f); // DAMAGED: busy for 30 frames
	o->attemptDamage(first);
	REQUIRE(busy(o));
	w.frames(10);
	DamageInfo second = hit(4.0f); // 70 -> 66: still DAMAGED, no state change, the expiry stays
	o->attemptDamage(second);
	REQUIRE(o->getBodyModule()->getDamageState() == BODY_DAMAGED);
	CHECK(framesUntilFree(w, o, 100) == 20);
	DamageInfo third = hit(30.0f); // 66 -> 36: REALLYDAMAGED, whose time is 0
	o->attemptDamage(third);
	REQUIRE(o->getBodyModule()->getDamageState() == BODY_REALLYDAMAGED);
	CHECK_FALSE(busy(o));

	Object *plain = w.unit("AbtNone", 'B', 500, 300);
	REQUIRE(plain != nullptr);
	DamageInfo h = hit(60.0f); // 100 -> 40: REALLYDAMAGED
	plain->attemptDamage(h);
	REQUIRE(plain->getBodyModule()->getDamageState() == BODY_REALLYDAMAGED);
	CHECK_FALSE(busy(plain));
}

TEST_CASE("active body transition: EnteringReallyDamagedTransitionTime only on entering REALLYDAMAGED, and healing sets nothing")
{
	CombatWorld w(kTransitionObjects);
	Object *o = w.unit("AbtReally", 'B', 400, 300);
	REQUIRE(o != nullptr);
	DamageInfo toDamaged = hit(30.0f); // DAMAGED, whose time is 0
	o->attemptDamage(toDamaged);
	REQUIRE(o->getBodyModule()->getDamageState() == BODY_DAMAGED);
	CHECK_FALSE(busy(o));
	DamageInfo toReally = hit(30.0f); // 70 -> 40: REALLYDAMAGED, 3 frames
	o->attemptDamage(toReally);
	REQUIRE(o->getBodyModule()->getDamageState() == BODY_REALLYDAMAGED);
	CHECK(busy(o));
	CHECK(framesUntilFree(w, o, 100) == 3);

	// attemptHealing (RW 0x8C3131) has no such block: healing back into a state with a time does not disable
	Object *d = w.unit("AbtDamaged", 'B', 500, 300);
	REQUIRE(d != nullptr);
	DamageInfo deep = hit(60.0f); // 100 -> 40: REALLYDAMAGED (no time for it)
	d->attemptDamage(deep);
	REQUIRE(d->getBodyModule()->getDamageState() == BODY_REALLYDAMAGED);
	REQUIRE_FALSE(busy(d));
	d->attemptHealing(20.0f, nullptr); // 40 -> 60: DAMAGED
	REQUIRE(d->getBodyModule()->getDamageState() == BODY_DAMAGED);
	CHECK_FALSE(busy(d));
}

TEST_CASE("active body transition binary facts: the block after the state change loop")
{
	const PeImage *pe = PeImage::fromEnvironment();
	if (!pe)
	{
		retailtest::printSkip("active body transition binary facts (RW_GAME_DAT unset)");
		return;
	}
	CHECK(pe->hex(0x8C43C3, 9) == "8b4620" "83f801" "75" "20" "8b"); // mov eax, [esi + 0x20] (the new state); cmp eax, 1; jne
	CHECK(pe->hex(0x8C43CE, 3) == "8b491c");                         // mov ecx, [ecx + 0x1C]: EnteringDamagedTransitionTime
	CHECK(pe->hex(0x8C43EB, 3) == "83f802");                         // cmp eax, 2
	CHECK(pe->hex(0x8C43F3, 3) == "8b4820");                         // mov ecx, [eax + 0x20]: EnteringReallyDamagedTransitionTime
	CHECK(pe->hex(0x8C441A, 3) == "506a08");                         // push eax (now + time); push 8 (TEMPORARILY_BUSY)
	CHECK(pe->u32At(0x8C441E) + 0x8C4422 == 0x6907F1);               // call setDisabledUntil
	// the field table RW 0xC71D68: rows { name, parser, 0, offset }
	bool damaged = false, really = false;
	for (std::uint32_t row = 0xC71D68; pe->u32At(row) != 0; row += 16)
	{
		const std::string name = pe->cstring(pe->u32At(row));
		if (name == "EnteringDamagedTransitionTime")
		{
			damaged = pe->u32At(row + 12) == 0x1C;
		}
		if (name == "EnteringReallyDamagedTransitionTime")
		{
			really = pe->u32At(row + 12) == 0x20;
		}
	}
	CHECK(damaged);
	CHECK(really);
}
