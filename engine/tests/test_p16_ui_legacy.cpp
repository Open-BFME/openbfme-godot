// OpenBFME tests: P16 must preserve the legacy lobby's persisted shape. GPL-3.0.

#include "AptPlayerTestUtil.h"
#include "StartShellFx.h"

#include "GameClient/CreateAHeroHeroList.h"
#include "GameClient/GUI/AptGadgetLayer.h"
#include "GameClient/GUI/AptScreens/AptCreateAHero.h"
#include "GameClient/GUI/AptScreens/AptSkirmish.h"
#include "GameClient/GUI/Shell/Shell.h"
#include "GameClient/GUI/ShellEnvironment.h"
#include "GameClient/GUI/Skirmish/SkirmishGameSetup.h"
#include "GameClient/GUI/Skirmish/SkirmishPreferences.h"
#include "GameClient/GUI/WindowManager.h"

#include <filesystem>
#include <string>
#include <vector>

TEST_CASE("p16 ui legacy: kept hero extension remains exactly eight slots on a retail map")
{
	OPENBFME_REQUIRE_START(s);
	starttest::ShellFx fx(*s, 1);
	MemorySkirmishProfiles profiles;
	REQUIRE(profiles.add(u"Legacy"));
	REQUIRE(profiles.setCurrent(u"Legacy"));
	fx.environment.profiles = &profiles;
	fx.shell->push("Skirmish.apt");
	fx.tick(90);
	auto *screen = dynamic_cast<AptSkirmish *>(fx.shell->top());
	REQUIRE(screen);
	REQUIRE(screen->setup());
	REQUIRE(screen->setup()->info().mapStartCount == LEGACY_MAX_SLOTS);
	fx.shell->pop();
	fx.tick(30);
	CHECK(profiles.profileValue(0, "OpenBFMEHeroes") == "-,-,-,-,-,-,-,-");
}

namespace
{
class NineStartSetupSource : public SkirmishSetupSource
{
public:
	std::vector<SkirmishFaction> fac;
	std::vector<SkirmishColor> col;
	std::vector<MapCacheEntry> map;
	std::vector<int> cash{ 1500 };

	NineStartSetupSource()
	{
		SkirmishFaction f;
		f.templateName = "FactionMen";
		f.side = "Men";
		f.displayLabel = "INI:FactionMen";
		f.playableSide = true;
		f.startingBuilding = "MenFortress";
		fac.push_back(f);

		SkirmishColor c;
		c.name = "Blue";
		c.rgb = 0xFF0000FFu;
		col.push_back(c);

		MapCacheEntry m;
		m.name = "maps/p16 nine/p16 nine.map";
		m.displayName = u"Nine Start Map";
		m.numPlayers = 9;
		m.isMultiplayer = true;
		m.isOfficial = true;
		map.push_back(m);
	}

	const std::vector<SkirmishFaction> &factions() const override { return fac; }
	const std::vector<SkirmishColor> &colors() const override { return col; }
	const std::vector<MapCacheEntry> &maps() const override { return map; }
	int defaultStartingCash() const override { return 1500; }
	const std::vector<int> &startingCashChoices() const override { return cash; }
	int mapContentsMask(const MapCacheEntry &) const override { return 1; }
	bool fileExists(const std::string &) const override { return true; }
	bool hasFileSystem() const override { return true; }
};
} // namespace

TEST_CASE("p16 ui: untouched extended skirmish slots persist no hero ID across fresh boot, reload, and strategic switch")
{
	using namespace apttest;
	MemorySource source;
	TestMovie emptyMovie;
	emptyMovie.setRootFrames({ {} });
	source.add("AptLevel0", emptyMovie);
	source.add("Skirmish", emptyMovie);

	RecordingShellServices services;
	WindowManager wm(source, services);
	GadgetSkinData skins;
	AptGadgetLayer layer(wm, source, skins);

	NineStartSetupSource setupSource;
	MemorySkirmishProfiles profiles;
	REQUIRE(profiles.add(u"WideProfile"));
	REQUIRE(profiles.setCurrent(u"WideProfile"));

	struct TempDirGuard
	{
		std::filesystem::path path;
		explicit TempDirGuard(std::filesystem::path p) : path(std::move(p))
		{
			std::error_code ec;
			std::filesystem::remove_all(path, ec);
		}
		~TempDirGuard()
		{
			std::error_code ec;
			std::filesystem::remove_all(path, ec);
		}
	} heroDir(std::filesystem::temp_directory_path() / "openbfme_p16_hero_slot_test");
	CreateAHeroHeroList heroes;
	CreateAHeroHero heroZero;
	heroZero.uniqueID = "HEROZERO0001";
	heroZero.name = u"HeroZero";
	std::string err;
	std::vector<std::string> loadErrors;
	heroes.load(nullptr, heroDir.path.u8string(), &loadErrors);
	REQUIRE_MESSAGE(heroes.save(heroZero, &err), err);
	REQUIRE(heroes.at(0) != nullptr);
	REQUIRE(heroes.at(0)->hero.uniqueID == "HEROZERO0001");

	CreateAHeroScreenContext cahCtx;
	cahCtx.heroes = &heroes;

	class StubNewGameSink : public NewGameSink
	{
	public:
		std::uint32_t newGameSeed() override { return 42; }
		void queueNewGame(const NewGameMessage &) override {}
		void startRefused(const std::u16string &, const std::u16string &) override {}
	} sink;

	ShellEnvironment env;
	env.skirmish = &setupSource;
	env.profiles = &profiles;
	env.newGame = &sink;
	env.createAHero = &cahCtx;

	AptScreenFactoryTable factories;
	factories.registerFactory("Skirmish.apt", [](AptScreenContext &ctx) {
		return std::make_unique<AptSkirmish>(ctx.windows, ctx.shell, ctx.environment);
	});
	Shell shell(wm, factories, services, env);

	const std::string kSixteenNone = "-,-,-,-,-,-,-,-,-,-,-,-,-,-,-,-";

	// 1. Fresh construction on a 9-start map -> shutdown must persist "-" for all 16 slots, never hero index 0.
	shell.push("Skirmish.apt");
	REQUIRE(shell.errors().empty());
	auto *screen = dynamic_cast<AptSkirmish *>(shell.top());
	REQUIRE(screen);
	REQUIRE(screen->setup());
	REQUIRE(screen->setup()->info().mapStartCount == 9);
	REQUIRE(screen->setup()->info().serializedSlotCount() == MAX_SLOTS);
	shell.pop();
	wm.update(16);
	CHECK(profiles.profileValue(0, "OpenBFMEHeroes") == kSixteenNone);

	// 2. Re-open from the saved profile -> restoreGame(0) succeeds and extended slots remain "-".
	shell.push("Skirmish.apt");
	REQUIRE(shell.errors().empty());
	screen = dynamic_cast<AptSkirmish *>(shell.top());
	REQUIRE(screen);
	REQUIRE_FALSE(screen->restoredGame().empty());
	shell.pop();
	wm.update(16);
	CHECK(profiles.profileValue(0, "OpenBFMEHeroes") == kSixteenNone);

	// 3. Switch to Strategic mode (restoreGame(1)) -> shutdown persists "-" for all 16 slots.
	shell.push("Skirmish.apt");
	REQUIRE(shell.errors().empty());
	screen = dynamic_cast<AptSkirmish *>(shell.top());
	REQUIRE(screen);
	CHECK(wm.setExtern("AptMapPreview::GameMapType", "Strategic"));
	shell.pop();
	wm.update(16);
	CHECK(profiles.profileValue(1, "OpenBFMEHeroes") == kSixteenNone);
}
