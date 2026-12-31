// OpenBFME. GPL-3.0.
// The hero notices of a real hero (GameClient/HeroNotices.h, RW 0x6A03A9): the retail rows, texts, name and picture. SKIPS when ROTWK_INSTALL / BFME2_INSTALL
// are unset.
#include "HudTestUtil.h"

#include "GameClient/GUI/AptScreens/InGameNotificationBox.h"
#include "GameClient/HeroNotices.h"
#include "GameClient/GUI/GameTextSource.h"
#include "GameClient/InGameHud.h"
#include "GameLogic/Object/Object.h"

using namespace hudtest;

namespace
{
// the English patterns of the retail text, so that the check does not depend on the install's language
struct Patterns : GameTextSource
{
	bool fetch(const std::string &label, std::u16string &out) const override
	{
		if (label == "HUD:HeroDeathMessage")
		{
			out = u"%s has fallen";
			return true;
		}
		if (label == "OBJECT:GandalfTheWhite")
		{
			out = u"Gandalf";
			return true;
		}
		return false;
	}
};
} // namespace

TEST_CASE("hero notices retail: Gandalf's death is told to his player, with his name, his picture and 2 seconds, in a box type the game has")
{
	if (!haveWorld("hero notices retail"))
	{
		return;
	}
	SharedWorld &s = shared();
	Rig rig(s);
	RecordingShellServices services;
	Patterns text;
	InGameHud::Config cfg{ *rig.game, *s.world, *s.mount->fs, services, rig.view, s.mouse, s.meta, nullptr };
	cfg.gameText = &text;
	InGameHud hud(cfg);
	std::string error;
	REQUIRE_MESSAGE(hud.boot(&error), error);
	const auto frames = [&](int n) {
		for (int i = 0; i < n; ++i)
		{
			hud.update(0.033);
			rig.game->advance(0.033);
		}
	};
	const Coord3D at = rig.freeSpot(1900, 1500, 250.0f);
	Object *gandalf = rig.make("GondorGandalf", at.x, at.y);
	REQUIRE(gandalf != nullptr);
	frames(5);
	hud.takeHeroNotices();
	gandalf->kill(DAMAGE_UNRESISTABLE, DEATH_NORMAL);
	frames(20);
	const std::vector<HeroNotice> got = hud.takeHeroNotices();
	REQUIRE(got.size() == 1u);
	CHECK(got[0].type == "HeroDeath");
	CHECK(got[0].message == u"Gandalf has fallen");
	CHECK(got[0].image == InGameHeroSelect::buttonImage(*gandalf));
	CHECK_FALSE(got[0].image.empty());
	CHECK(got[0].timeoutMs == 2000u);

	NotificationBoxSettings box;
	REQUIRE_MESSAGE(NotificationBoxSettings::load(*s.mount->fs, box, &error), error);
	for (const char *type : { "HeroInitialSpawn", "HeroRespawn", "HeroDeath" })
	{
		InGameNotificationBoxMovieClip::Notice n;
		CHECK(InGameNotificationBoxMovieClip::makeTextNotice(box, &text, type, got[0].message, 2000, got[0].image, n));
		CHECK(n.message == got[0].message);
		CHECK(n.icon == got[0].image);
		CHECK(n.timeoutMs == 2000u);
		CHECK_FALSE(n.opaque);
	}
}
