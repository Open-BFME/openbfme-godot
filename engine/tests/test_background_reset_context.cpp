// OpenBFME unit tests: a world whose finished game is reset in the background (RetailObjectWorld::resetAfterGameInBackground) is still the selected one
// afterwards when another world is loaded too, and does not take the place of a world selected in the meantime. Synthetic worlds, no retail data.

#include "doctest.h"

#include "IniTestUtil.h"

#include "GameLogic/Object/RetailObjectWorld.h"

#include <memory>
#include <string>

namespace
{
struct World
{
	initest::Fixture fx;
	std::unique_ptr<RetailObjectWorld> world;
	explicit World(const std::string &audioName)
	{
		fx.mount({ { "Data\\INI\\Default\\SoundEffects.ini", "AudioEvent DefaultSoundEffect\n  Volume = 100\n  Type = ui everyone\n  Type = +DEFAULT\nEnd\n" },
			{ "Data\\INI\\SoundEffects.ini", "AudioEvent " + audioName + "\n  Sounds = x\n  Type = ui everyone\nEnd\n" },
			{ "maps\\m\\map.ini", "Object MapUnit\nEnd\n" } });
		world = std::make_unique<RetailObjectWorld>(fx.fsys);
		std::string error;
		REQUIRE_MESSAGE(world->load(&error), error);
	}
	// a game on a map that changed the world; its end leaves the reset to a worker
	void playAndResetInBackground()
	{
		std::string error;
		REQUIRE_MESSAGE(world->beginGame(&error), error);
		world->applyMapIni("maps\\m");
		REQUIRE(world->changedSinceLoad());
		world->resetAfterGameInBackground();
		world->endGame();
		REQUIRE(world->resetPending());
	}
};
} // namespace

TEST_CASE("RetailObjectWorld background reset: the selected world is selected again after a context scope, with another world loaded")
{
	World other("OnlyOther"), played("OnlyPlayed");
	REQUIRE(played.world->isCurrentContext());
	played.playAndResetInBackground();
	CHECK(RetailObjectWorld::currentContext() == other.world.get()); // its stores are gone: the other one stands in
	{
		auto scope = played.world->enterContext();
		CHECK(played.world->isCurrentContext());
		CHECK_FALSE(played.world->resetPending());
	}
	CHECK(played.world->isCurrentContext());
}

TEST_CASE("RetailObjectWorld background reset: the selected world is selected again when its first use finishes the reset")
{
	World other("OnlyOther"), played("OnlyPlayed");
	played.playAndResetInBackground();
	(void)played.world->things();
	CHECK_FALSE(played.world->resetPending());
	CHECK(played.world->isCurrentContext());
}

TEST_CASE("RetailObjectWorld background reset: a world that was not selected, or was replaced since, does not become the selected one")
{
	World played("OnlyPlayed"), other("OnlyOther");
	played.playAndResetInBackground();
	REQUIRE(other.world->isCurrentContext());
	(void)played.world->things();
	CHECK(other.world->isCurrentContext());

	World selected("OnlySelected"), again("OnlyAgain");
	again.playAndResetInBackground();
	World later("OnlyLater"); // loaded, so selected, while the reset runs
	{
		auto scope = again.world->enterContext();
		CHECK(again.world->isCurrentContext());
	}
	CHECK(later.world->isCurrentContext());
}
