// OpenBFME unit tests. GPL-3.0.
// OilSpillUpdate (RW 0x88F97A / BFME2 0x88C30E; Create-a-Hero's oil drums): the module lays a BreadcrumbName object for the object's controlling player
// where it stands at first and then each time it stands IgnitionWeaponSpacing or more (2D, z not read) from the last point it laid; a BreadcrumbName that
// is no template still records the point; the points survive the module's xfer.

#include "doctest.h"

#include "CombatTestUtil.h"

#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/OilSpillUpdate.h"
#include "GameLogic/Module/UnportedModule.h"
#include "GameLogic/Object/Object.h"

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace
{
const char kOilSpillINI[] =
	"Object TestBreadcrumb\n"
	"  KindOf = INERT\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 1\n"
	"  End\n"
	"End\n"
	"Object TestOilDrum\n"
	"  KindOf = INERT\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 1\n"
	"  End\n"
	"  Behavior = OilSpillUpdate ModuleTag_SpillOil\n"
	"    BreadcrumbName = TestBreadcrumb\n"
	"    IgnitionWeaponSpacing = 20\n"
	"    AliveOnly = Yes\n"
	"    OilSpillFX = None\n"
	"  End\n"
	"End\n"
	"Object TestOilDrumNoCrumb\n"
	"  KindOf = INERT\n"
	"  Body = ActiveBody ModuleTag_Body\n"
	"    MaxHealth = 1\n"
	"  End\n"
	"  Behavior = OilSpillUpdate ModuleTag_SpillOil\n"
	"    BreadcrumbName = NoSuchBreadcrumb\n"
	"    IgnitionWeaponSpacing = 20\n"
	"  End\n"
	"End\n";

struct OilSpillWorld : combattest::CombatWorld
{
	OilSpillWorld()
	{
		const std::string err = w.load(kOilSpillINI);
		REQUIRE_MESSAGE(err.empty(), err);
	}
	std::vector<Object *> crumbs()
	{
		std::vector<Object *> out;
		for (Object *o = logic->getFirstObject(); o; o = o->getNextObject())
		{
			if (o->getTemplate()->getName() == "TestBreadcrumb")
			{
				out.push_back(o);
			}
		}
		return out;
	}
	void moveTo(Object *o, float x, float y, float z = 0.0f)
	{
		const Coord3D p{ x, y, z };
		o->setPosition(&p);
		logic->runLogicFrame();
	}
};

OilSpillUpdate *oilSpill(Object &o)
{
	for (const std::unique_ptr<BehaviorModule> &m : o.modules())
	{
		if (auto *u = dynamic_cast<OilSpillUpdate *>(m.get()))
		{
			return u;
		}
	}
	return nullptr;
}
} // namespace

TEST_CASE("OilSpillUpdate: a breadcrumb where the drum starts, then one each IgnitionWeaponSpacing or more in 2D (RW 0x88F97A)")
{
	OilSpillWorld world;
	Object *drum = world.spawn("TestOilDrum", 50.0f, 50.0f);
	REQUIRE(drum != nullptr);
	OilSpillUpdate *mod = oilSpill(*drum);
	REQUIRE(mod != nullptr);
	world.logic->runLogicFrame(); // the constructor wakes the module next frame (RW 0x850C32(obj, 1))
	world.logic->runLogicFrame();

	// the first update lays the first point: no point yet, nothing to compare
	REQUIRE(mod->points().size() == 1u);
	CHECK(mod->points()[0].x == 50.0f);
	CHECK(mod->points()[0].y == 50.0f);
	std::vector<Object *> crumbs = world.crumbs();
	REQUIRE(crumbs.size() == 1u);
	CHECK(crumbs[0]->getPosition()->x == 50.0f);
	CHECK(crumbs[0]->getPosition()->y == 50.0f);
	CHECK(crumbs[0]->getControllingPlayer() == drum->getControllingPlayer()); // RW 0x68B678: the drum's controlling player

	// standing still and below the spacing: nothing
	world.logic->runLogicFrame();
	world.moveTo(drum, 69.0f, 50.0f);
	CHECK(mod->points().size() == 1u);
	// height is not read (RW 0x405482: sqrt(y * y + x * x))
	world.moveTo(drum, 50.0f, 50.0f, 100.0f);
	CHECK(mod->points().size() == 1u);
	CHECK(world.crumbs().size() == 1u);

	// exactly the spacing (12, 16 -> 20) lays the next one (fcomip / jb: only below it is skipped)
	world.moveTo(drum, 62.0f, 66.0f);
	REQUIRE(mod->points().size() == 2u);
	CHECK(mod->points()[1].x == 62.0f);
	CHECK(mod->points()[1].y == 66.0f);
	CHECK(world.crumbs().size() == 2u);
	// measured from the last point, not the first
	world.moveTo(drum, 50.0f, 50.0f);
	CHECK(mod->points().size() == 3u);
	CHECK(world.crumbs().size() == 3u);
}

TEST_CASE("OilSpillUpdate: a BreadcrumbName that is no template still records the point (RW 0x88FA74), and the points survive xfer")
{
	OilSpillWorld world;
	Object *drum = world.spawn("TestOilDrumNoCrumb", 50.0f, 50.0f);
	REQUIRE(drum != nullptr);
	OilSpillUpdate *mod = oilSpill(*drum);
	REQUIRE(mod != nullptr);
	world.logic->runLogicFrame();
	world.logic->runLogicFrame();
	world.moveTo(drum, 80.0f, 50.0f);
	REQUIRE(mod->points().size() == 2u);
	CHECK(world.crumbs().empty());
	int named = 0; // two points, one line
	for (const std::string &e : world.logic->report().errors)
	{
		named += e == "OilSpillUpdate of TestOilDrumNoCrumb: BreadcrumbName 'NoSuchBreadcrumb' is not a template; no crumb is laid";
	}
	CHECK(named == 1);

	XferSave saver;
	mod->xfer(saver);
	const std::vector<std::uint8_t> bytes = saver.data();
	world.moveTo(drum, 120.0f, 50.0f);
	CHECK(mod->points().size() == 3u);

	XferLoad loader(bytes);
	mod->xfer(loader);
	CHECK(loader.atEnd());
	REQUIRE(mod->points().size() == 2u);
	CHECK(mod->points()[1].x == 80.0f);
	CHECK(mod->points()[1].y == 50.0f);
}

TEST_CASE("OilSpillUpdate: an object without a controlling player lays no crumb and is named in the report")
{
	OilSpillWorld world;
	Object *drum = world.spawn("TestOilDrum", 50.0f, 50.0f);
	REQUIRE(drum != nullptr);
	drum->setTeam(nullptr);
	REQUIRE(drum->getControllingPlayer() == nullptr);
	world.logic->runLogicFrame();
	world.logic->runLogicFrame();
	CHECK(oilSpill(*drum)->points().size() == 1u);
	CHECK(world.crumbs().empty());
	int named = 0;
	for (const std::string &e : world.logic->report().errors)
	{
		named += e == "OilSpillUpdate of TestOilDrum: the object has no controlling player; no crumb is laid";
	}
	CHECK(named == 1);
}

TEST_CASE("OilSpillUpdate: an unordered distance lays nothing (RW 0x88FA11: fcomip / jb takes the skip)")
{
	OilSpillWorld world;
	Object *drum = world.spawn("TestOilDrum", 50.0f, 50.0f);
	REQUIRE(drum != nullptr);
	OilSpillUpdate *mod = oilSpill(*drum);
	REQUIRE(mod != nullptr);
	world.logic->runLogicFrame();
	world.logic->runLogicFrame();
	REQUIRE(mod->points().size() == 1u); // the first point has nothing to compare
	// this world's own template data; the comparison is unordered from here on
	const_cast<OilSpillUpdateModuleData *>(static_cast<const OilSpillUpdateModuleData *>(mod->getModuleData()))->m_ignitionWeaponSpacing =
		std::numeric_limits<float>::quiet_NaN();
	world.moveTo(drum, 90.0f, 50.0f);
	world.moveTo(drum, 130.0f, 50.0f);
	CHECK(mod->points().size() == 1u);
	CHECK(world.crumbs().size() == 1u);
}

TEST_CASE("OilSpillUpdate: a save from before the port (the unported shell's version 1 block) still loads, asleep; a version 3 is refused")
{
	OilSpillWorld world;
	Object *drum = world.spawn("TestOilDrum", 50.0f, 50.0f);
	REQUIRE(drum != nullptr);
	OilSpillUpdate *mod = oilSpill(*drum);
	REQUIRE(mod != nullptr);
	world.logic->runLogicFrame();
	world.logic->runLogicFrame();
	REQUIRE(mod->points().size() == 1u);
	UnportedUpdateModule shell(drum, mod->getModuleData(), MODULEINTERFACE_UPDATE);
	shell.update();
	REQUIRE(shell.calls() == 1u);
	XferSave old;
	shell.xfer(old);
	REQUIRE(old.data().front() == 1);
	XferLoad load(old.data());
	mod->xfer(load);
	CHECK(load.atEnd());
	CHECK(mod->points().empty());
	CHECK(mod->friend_getNextCallFrame() == (UnsignedInt)UPDATE_SLEEP_FOREVER);
	XferSave now;
	mod->xfer(now);
	CHECK(now.data().front() == 2);
	std::vector<std::uint8_t> future = now.data();
	future.front() = 3;
	XferLoad bad(future);
	CHECK_THROWS_AS(mod->xfer(bad), XferException);
}
