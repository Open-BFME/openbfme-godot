// OpenBFME unit tests. GPL-3.0.
// The number of a control group beside its selected units (RW 0x6792F7, 0x673F6D; GameClient/DrawGroupInfo.h, DrawableIconUI list 3). The retail cases SKIP
// loudly without the installs.

#include "doctest.h"

#include "HudTestUtil.h"

#include "Common/INI.h"
#include "Common/Player.h"
#include "GameClient/DrawGroupInfo.h"
#include "GameClient/DrawableIconUI.h"
#include "GameClient/GameTextTableSource.h"
#include "GameClient/GUI/ShellServices.h"
#include "GameClient/InGameHud.h"
#include "GameLogic/Damage.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Object/Contain/HordeContainRuntime.h"
#include "GameLogic/Object/Object.h"

#include <memory>
#include <string>
#include <vector>

using namespace hudtest;

namespace
{
struct Fixed : FontMetricsSource
{
	int fontHeight(const GameFont &) override { return 13; }
	int textWidth(const GameFont &, const UnicodeString &text) override { return 6 * (int)text.size(); }
	int wrappedHeight(const GameFont &f, const UnicodeString &, int) override { return fontHeight(f); }
};

struct Scene
{
	Fixed metrics;
	Rig rig;
	RecordingShellServices services;
	GameTextTableSource text;
	std::unique_ptr<InGameHud> hud;
	Coord3D at;

	explicit Scene(SharedWorld &s) : rig(s)
	{
		std::string error;
		REQUIRE_MESSAGE(text.table.loadRetail(*s.mount->fs, &error), error);
		InGameHud::Config cfg{ *rig.game, *s.world, *s.mount->fs, services, rig.view, s.mouse, s.meta, &text };
		hud = std::make_unique<InGameHud>(cfg);
		REQUIRE_MESSAGE(hud->boot(&error), error);
		hud->setFontMetrics(&metrics);
		hud->setWindowSize(1024, 768);
		rig.view.setScreen(1024, 768);
		IconUISettings is;
		is.showObjectHealth = true;
		is.allHealthBars = true; // a soldier shows his bar too: the place to compare with
		is.text = &text;
		hud->setIconUISettings(is);
		at = rig.freeSpot(1500, 1500, 250.0f);
		rig.lookAt(at);
	}
	~Scene() { hud.reset(); }
	void frames(int n)
	{
		for (int i = 0; i < n; ++i)
		{
			hud->update(0.033);
			rig.game->advance(0.033);
		}
	}
	void select(const std::vector<Object *> &objects)
	{
		hud->input().ui().deselectAll(true);
		for (Object *o : objects)
		{
			hud->input().ui().selectObject(o->getID());
		}
		frames(2);
	}
	void ctrl(int digitKey)
	{
		hud->key(KEY_LCTRL, KEY_STATE_DOWN | KEY_STATE_LCONTROL);
		hud->key(digitKey, KEY_STATE_DOWN | KEY_STATE_LCONTROL);
		hud->key(digitKey, KEY_STATE_UP | KEY_STATE_LCONTROL);
		hud->key(KEY_LCTRL, KEY_STATE_UP);
		frames(20);
	}
	std::vector<IconUIOp> numbers()
	{
		std::vector<IconUIOp> out;
		for (const IconUIOp &op : hud->iconOps())
		{
			if (op.kind == IconUIOp::TEXT && !op.font.name.empty())
			{
				out.push_back(op);
			}
		}
		return out;
	}
	// the upper left corner of an object's health bar (its outer frame is 3 pixels out)
	ICoord2D barOf(const Object &o)
	{
		for (const IconUIOp &op : hud->iconOps())
		{
			if (op.object == o.getID() && op.kind == IconUIOp::OPEN_RECT)
			{
				return { (int)op.x + 3, (int)op.y + 3 };
			}
		}
		FAIL("no health bar");
		return { 0, 0 };
	}
};
} // namespace

TEST_CASE("group number: the block's rows (RW 0xBF1F88); of a Pixel and a Percent row for one axis the last one read counts")
{
	DrawGroupInfo info;
	std::string error;
	REQUIRE_MESSAGE(DrawGroupInfo::scan("DrawGroupInfo\n  UsePlayerColor = Yes\n  ColorForText = R:1 G:2 B:3 A:255\n  ColorForTextDropShadow = R:4 G:5 B:6 A:128\n"
										"  DropShadowOffsetX = 2\n  DropShadowOffsetY = 3\n  FontName = \"Some Font\"\n  FontSize = 14\n  FontIsBold = Yes\n"
										"  DrawPositionXPixel = 7\n  DrawPositionXPercent = 50%\n  DrawPositionYPercent = 25%\n  DrawPositionYPixel = -4\nEnd\n",
						info, &error),
		error);
	CHECK(info.usePlayerColor);
	CHECK(info.colorForText == 0xFF010203u);
	CHECK(info.colorForDropShadow == 0x80040506u);
	CHECK(info.dropShadowOffsetX == 2);
	CHECK(info.dropShadowOffsetY == 3);
	CHECK(info.fontName == "Some Font");
	CHECK(info.fontSize == 14);
	CHECK(info.fontIsBold);
	CHECK(DrawGroupInfo::place(info.x, 100, 41) == 120); // (int)(41 * 0.5 + 100)
	CHECK(DrawGroupInfo::place(info.y, 100, 41) == 96);
	CHECK_FALSE(DrawGroupInfo::scan("; nothing\n", info, &error));
	CHECK(error == "data\\ini\\drawgroupinfo.ini: no DrawGroupInfo block");
}

TEST_CASE("group number retail: Ctrl+3 on a hero shows 3 up and left of his health bar while he is selected, and no other unit's")
{
	if (!haveWorld("group number"))
	{
		return;
	}
	Scene s(shared());
	Object *hero = s.rig.make("GondorBoromir", s.at.x, s.at.y);
	Object *other = s.rig.make("GondorFaramir", s.at.x + 60.0f, s.at.y);
	s.frames(10);
	s.select({ hero });
	CHECK(s.numbers().empty());
	s.ctrl(KEY_3);
	REQUIRE(DrawGroupInfo::squadNumberOf(*s.rig.local, *hero) == 3);
	s.select({ hero, other });
	std::vector<IconUIOp> n = s.numbers();
	REQUIRE(n.size() == 1);
	CHECK(n[0].object == hero->getID());
	CHECK(n[0].text == "3");
	CHECK(n[0].font.name == "Albertus MT");
	CHECK(n[0].font.pointSize == 12);
	CHECK_FALSE(n[0].font.bold);
	CHECK(n[0].color == 0xFFFFFFFFu);
	CHECK(n[0].dropColor == 0xFF000000u);
	CHECK(n[0].dropX == 1);
	CHECK(n[0].dropY == 1);
	const ICoord2D bar = s.barOf(*hero);
	CHECK((int)n[0].x == bar.x - 6);
	CHECK((int)n[0].y == bar.y - 13);
	// a HUD without the device's fonts places it with the stand-in measure (12 points: 8 wide, 16 high)
	s.hud->setFontMetrics(nullptr);
	s.frames(1);
	n = s.numbers();
	REQUIRE(n.size() == 1);
	CHECK((int)n[0].x == s.barOf(*hero).x - 8);
	CHECK((int)n[0].y == s.barOf(*hero).y - 16);
	s.hud->setFontMetrics(&s.metrics);
	// another group takes him over (an object is in one group), and nothing is drawn for a unit that is not selected
	s.select({ hero });
	s.ctrl(KEY_0);
	n = s.numbers();
	REQUIRE(n.size() == 1);
	CHECK(n[0].text == "0");
	s.select({ other });
	CHECK(s.numbers().empty());
}

TEST_CASE("group number retail: a battalion shows one number, at its banner carrier, else at its first member")
{
	if (!haveWorld("group number"))
	{
		return;
	}
	Scene s(shared());
	Object *horde = s.rig.make("GondorFighterHorde", s.at.x, s.at.y);
	s.frames(30);
	s.select({ horde });
	s.ctrl(KEY_1);
	HordeContain *contain = dynamic_cast<HordeContain *>(horde->getContain());
	REQUIRE(contain != nullptr);
	REQUIRE_FALSE(contain->getContainedItemsList()->empty());
	Object *standIn = contain->bannerCarrier() ? s.rig.logic().findObjectByID(contain->bannerCarrier()) : contain->getContainedItemsList()->front();
	REQUIRE(standIn != nullptr);
	std::vector<IconUIOp> n = s.numbers();
	REQUIRE(n.size() == 1);
	CHECK(n[0].object == horde->getID());
	CHECK(n[0].text == "1");
	const ICoord2D bar = s.barOf(*standIn);
	CHECK((int)n[0].x == bar.x - 6);
	CHECK((int)n[0].y == bar.y - 13);
}
