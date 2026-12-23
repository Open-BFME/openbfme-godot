// OpenBFME unit tests. GPL-3.0.
// DestroyEnvironmentUpdate (RW 0x8AFEB5 / BFME2 0x8AC84B; Part the Heavens): it takes the first ENVIRONMENT object with a RainOfFireUpdate, takes its
// scale down from StartTime on over DestructionTime and removes the object; without one it sleeps forever. The rain here is a stand-in with the two-slot
// interface (RainOfFireUpdate is not ported). A logic frame is 200 ms.

#include "doctest.h"

#include "CombatTestUtil.h"

#include "Common/StateHash.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/DestroyEnvironmentUpdate.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Object/Object.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace
{
class TestRain : public UpdateModule, public RainOfFireUpdateInterface
{
public:
	OBFME_MODULE_XFER(TestRain)
	TestRain(Thing *thing, const ModuleData *data)
		: UpdateModule(thing, data)
	{
	}
	UpdateSleepTime update() override { return UPDATE_SLEEP_FOREVER; }
	void setScale(float s) override { log().push_back(s); }
	void addScale(float d) override { log().push_back(d); }
	static std::vector<float> &log()
	{
		static std::vector<float> calls;
		return calls;
	}
};
void TestRain::xfer(Xfer &x) { xferUpdateModule(x); }

// StartTime 3 frames, DestructionTime 4 frames
const char kIni[] =
	"Object TestHeavens\n"
	"  KindOf = NO_COLLIDE\n"
	"  Behavior = DestroyEnvironmentUpdate ModuleTag_01\n"
	"    StartTime = 600\n"
	"    DestructionTime = 800\n"
	"  End\n"
	"End\n"
	"Object TestRainKindOnly\n"
	"  KindOf = NO_COLLIDE ENVIRONMENT\n"
	"End\n"
	"Object TestRainModuleOnly\n"
	"  KindOf = NO_COLLIDE\n"
	"  Behavior = RainOfFireUpdate ModuleTag_01\n"
	"  End\n"
	"End\n"
	"Object TestRainOfFire\n"
	"  KindOf = NO_COLLIDE ENVIRONMENT\n"
	"  Behavior = RainOfFireUpdate ModuleTag_01\n"
	"  End\n"
	"End\n";

struct RainWorld : combattest::CombatWorld
{
	explicit RainWorld(bool portedRain = true)
	{
		TestRain::log().clear();
		if (portedRain)
		{
			w.modules.bindModuleProc("RainOfFireUpdate", MODULETYPE_BEHAVIOR,
				[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
					return std::make_unique<TestRain>(thing, data);
				});
		}
		const std::string err = w.load(kIni);
		REQUIRE_MESSAGE(err.empty(), err);
	}
	DestroyEnvironmentUpdate *heavens(Object *&obj)
	{
		obj = spawn("TestHeavens", 50.0f, 50.0f);
		REQUIRE(obj != nullptr);
		auto *mod = dynamic_cast<DestroyEnvironmentUpdate *>(obj->findModule("DestroyEnvironmentUpdate"));
		REQUIRE(mod != nullptr);
		return mod;
	}
	void frames(int n)
	{
		for (int i = 0; i < n; ++i)
		{
			logic->runLogicFrame();
		}
	}
};
const UnsignedInt kForever = (UnsignedInt)UPDATE_SLEEP_FOREVER;
} // namespace

TEST_CASE("DestroyEnvironmentUpdate: without a rain of fire it sleeps forever from its first update, as with the retail data (RW 0x8AFEC1)")
{
	RainWorld world;
	world.spawn("TestRainKindOnly", 10.0f, 10.0f);
	Object *moduleOnly = world.spawn("TestRainModuleOnly", 20.0f, 10.0f);
	Object *obj = nullptr;
	DestroyEnvironmentUpdate *mod = world.heavens(obj);
	world.frames(12);
	CHECK(mod->rain() == INVALID_ID);
	CHECK(mod->friend_getNextCallFrame() == kForever);
	CHECK(TestRain::log().empty());
	CHECK(!moduleOnly->isDestroyed());
}

TEST_CASE("DestroyEnvironmentUpdate: an unported RainOfFireUpdate has no interface and is left alone")
{
	RainWorld world(false);
	Object *rain = world.spawn("TestRainOfFire", 10.0f, 10.0f);
	Object *obj = nullptr;
	DestroyEnvironmentUpdate *mod = world.heavens(obj);
	world.frames(12);
	CHECK(mod->friend_getNextCallFrame() == kForever);
	CHECK(!rain->isDestroyed());
}

TEST_CASE("DestroyEnvironmentUpdate: the rain keeps its scale until StartTime, loses 1 / DestructionTime a frame, is set to 0 and removed (RW 0x8AFEB5)")
{
	RainWorld world;
	world.frames(5); // the start frame is not 0
	const ObjectID older = world.spawn("TestRainOfFire", 10.0f, 10.0f)->getID();
	const ObjectID newer = world.spawn("TestRainOfFire", 30.0f, 10.0f)->getID();
	Object *obj = nullptr;
	DestroyEnvironmentUpdate *mod = world.heavens(obj);
	const UnsignedInt start = world.logic->getFrame();
	CHECK(start == 5u);
	CHECK(mod->startFrame() == start);
	world.frames(1);
	CHECK(mod->friend_getNextCallFrame() == start + 3u); // sleeps the rest of StartTime
	world.frames(1);
	CHECK(TestRain::log().empty());
	world.frames(1);
	CHECK(mod->rain() == newer); // the partition manager's list starts with the newest object
	CHECK(TestRain::log() == std::vector<float>{ -0.25f }); // elapsed 3 has run
	world.frames(3); // elapsed 4 .. 6
	CHECK(TestRain::log() == std::vector<float>{ -0.25f, -0.25f, -0.25f, -0.25f });
	REQUIRE(world.logic->findObjectByID(newer) != nullptr);
	world.frames(1); // elapsed 7: the end
	CHECK(TestRain::log().size() == 5u);
	CHECK(TestRain::log().back() == 0.0f);
	CHECK(mod->rain() == INVALID_ID);
	CHECK(world.logic->findObjectByID(newer) == nullptr);
	CHECK(world.logic->findObjectByID(older) != nullptr);
	world.frames(1); // it looks again: the other rain is past its time at once
	CHECK(TestRain::log().size() == 6u);
	CHECK(world.logic->findObjectByID(older) == nullptr);
	world.frames(1);
	CHECK(TestRain::log().size() == 6u);
	CHECK(mod->friend_getNextCallFrame() == kForever);
}

TEST_CASE("DestroyEnvironmentUpdate: deleting its object ends the rain it has found (RW 0x8AFDD1)")
{
	RainWorld world;
	const ObjectID rain = world.spawn("TestRainOfFire", 10.0f, 10.0f)->getID();
	Object *obj = nullptr;
	DestroyEnvironmentUpdate *mod = world.heavens(obj);
	world.frames(2);
	REQUIRE(mod->rain() == rain);
	world.logic->destroyObject(obj);
	world.frames(2);
	CHECK(TestRain::log() == std::vector<float>{ 0.0f });
	CHECK(world.logic->findObjectByID(rain) == nullptr);
}

TEST_CASE("DestroyEnvironmentUpdate: the snapshot keeps the rain; the unported shell's version 1 block loads asleep; a version 3 is refused")
{
	RainWorld world;
	const ObjectID rain = world.spawn("TestRainOfFire", 10.0f, 10.0f)->getID();
	world.frames(5); // the start frame is not 0
	Object *obj = nullptr;
	DestroyEnvironmentUpdate *mod = world.heavens(obj);
	const auto hash = [mod]() { StateHasher h; mod->crc(h); return h.value(); };
	const auto fresh = hash();
	world.frames(2);
	REQUIRE(mod->rain() == rain);
	const auto found = hash();
	CHECK(found != fresh); // tolerance: a different state must hash differently, no value is pinned
	XferSave now;
	mod->xfer(now);
	CHECK(now.data().front() == 2);

	UnportedUpdateModule shell(obj, mod->getModuleData(), MODULEINTERFACE_UPDATE);
	shell.update();
	XferSave old;
	shell.xfer(old);
	REQUIRE(old.data().front() == 1);
	XferLoad loadOld(old.data());
	mod->xfer(loadOld);
	CHECK(loadOld.atEnd());
	CHECK(mod->rain() == INVALID_ID);
	CHECK(mod->startFrame() == 0u);
	CHECK(mod->friend_getNextCallFrame() == kForever);

	XferLoad loadNow(now.data());
	mod->xfer(loadNow);
	CHECK(loadNow.atEnd());
	CHECK(mod->rain() == rain);
	CHECK(mod->startFrame() == 5u);
	CHECK(hash() == found);
	XferSave again;
	mod->xfer(again);
	CHECK(again.data() == now.data());

	std::vector<std::uint8_t> future = now.data();
	future.front() = 3;
	XferLoad bad(future);
	CHECK_THROWS_AS(mod->xfer(bad), XferException);
}
