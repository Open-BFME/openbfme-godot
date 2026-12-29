// OpenBFME unit tests: a world whose finished game is reset in the background (RetailObjectWorld::resetAfterGameInBackground) is still the selected one
// afterwards when another world is loaded too, and does not take the place of a world selected in the meantime. Synthetic worlds, no retail data.

#include "doctest.h"

#include "IniTestUtil.h"

#include "GameLogic/Object/RetailObjectWorld.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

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

TEST_CASE("RetailObjectWorld background reset: the selected world is selected again although the world that stood in for it is gone")
{
	World oldest("OnlyOldest");
	auto standIn = std::make_unique<World>("OnlyStandIn");
	World played("OnlyPlayed");
	played.playAndResetInBackground();
	REQUIRE(standIn->world->isCurrentContext());
	standIn.reset();
	CHECK(oldest.world->isCurrentContext());
	(void)played.world->things();
	CHECK(played.world->isCurrentContext());
}

TEST_CASE("RetailObjectWorld background reset: a world loaded at the address of the one that stood in keeps its selection")
{
	World first("OnlyFirst"), second("OnlySecond");
	std::optional<RetailObjectWorld> slot; // both worlds live in it, one after the other
	std::string error;
	slot.emplace(first.fx.fsys);
	REQUIRE_MESSAGE(slot->load(&error), error);
	World played("OnlyPlayed");
	played.playAndResetInBackground();
	REQUIRE(slot->isCurrentContext());
	slot.reset();
	slot.emplace(second.fx.fsys);
	REQUIRE_MESSAGE(slot->load(&error), error);
	(void)played.world->things();
	CHECK(slot->isCurrentContext());
}

TEST_CASE("RetailObjectWorld background reset: a first use inside another world's scope leaves that scope its world")
{
	World other("OnlyOther"), played("OnlyPlayed");
	played.playAndResetInBackground();
	{
		auto scope = other.world->enterContext();
		CHECK(played.world->resetPending()); // the scope is the other world's: nothing waits for this one
		(void)played.world->things();
		CHECK_FALSE(played.world->resetPending());
		CHECK(other.world->isCurrentContext());
	}
	CHECK(played.world->isCurrentContext());
}

TEST_CASE("RetailObjectWorld background reset: another world's scope does not wait for the reset")
{
	World other("OnlyOther"), played("OnlyPlayed");
	played.playAndResetInBackground();
	{
		auto scope = other.world->enterContext();
		CHECK(other.world->isCurrentContext());
	}
	CHECK(played.world->resetPending());
	CHECK(other.world->isCurrentContext());
	(void)played.world->things();
	CHECK(played.world->isCurrentContext());
}

TEST_CASE("RetailObjectWorld background reset: a game that ends inside its world's scope leaves the world selected before the scope")
{
	World played("OnlyPlayed"), other("OnlyOther");
	{
		auto scope = played.world->enterContext();
		played.playAndResetInBackground();
	}
	CHECK(other.world->isCurrentContext());
	(void)played.world->things();
	CHECK(other.world->isCurrentContext());
}

TEST_CASE("RetailObjectWorld background reset: of two worlds that are reset the last selected one is selected again, whichever is done first")
{
	for (const bool lastFirst : { false, true })
	{
		CAPTURE(lastFirst);
		World first("OnlyFirst"), last("OnlyLast");
		first.playAndResetInBackground();
		last.playAndResetInBackground();
		(void)(lastFirst ? last : first).world->things();
		(void)(lastFirst ? first : last).world->things();
		CHECK(last.world->isCurrentContext());
	}
}

TEST_CASE("RetailObjectWorld background reset: a world destroyed during its reset leaves the other one selected")
{
	World other("OnlyOther");
	auto played = std::make_unique<World>("OnlyPlayed");
	played->playAndResetInBackground();
	{
		auto scope = other.world->enterContext();
		played.reset();
	}
	CHECK(other.world->isCurrentContext());
}

TEST_CASE("RetailObjectWorld background reset: a world destroyed during its reset, inside a third world's scope, leaves the one that stood in selected")
{
	World third("OnlyThird"), standIn("OnlyStandIn");
	auto played = std::make_unique<World>("OnlyPlayed");
	played->playAndResetInBackground();
	REQUIRE(standIn.world->isCurrentContext());
	{
		auto scope = third.world->enterContext();
		CHECK(third.world->isCurrentContext());
		played.reset();
	}
	CHECK(standIn.world->isCurrentContext());
}

TEST_CASE("RetailObjectWorld: scopes of worlds a thread has not registered leave nothing behind on that thread")
{
	World a("OnlyA"), b("OnlyB");
	bool inner = false, outer = false, clean = false;
	std::thread worker([&] {
		{
			auto scopeA = a.world->enterContext();
			{
				auto scopeB = b.world->enterContext();
				inner = b.world->isCurrentContext();
			}
			outer = a.world->isCurrentContext();
		}
		clean = RetailObjectWorld::currentContext() == nullptr;
	});
	worker.join();
	CHECK(inner);
	CHECK(outer);
	CHECK(clean);
	CHECK(b.world->isCurrentContext()); // the owner's thread is untouched
}

TEST_CASE("RetailObjectWorld background reset: another world's scope leaves the order of the worlds alone")
{
	World scoped("OnlyScoped");
	auto standIn = std::make_unique<World>("OnlyStandIn");
	World earlier("OnlyEarlier");
	auto selected = std::make_unique<World>("OnlySelected");
	earlier.playAndResetInBackground();
	selected->playAndResetInBackground();
	REQUIRE(standIn->world->isCurrentContext()); // the two selected last are being reset
	{
		auto scope = scoped.world->enterContext();
		CHECK(scoped.world->isCurrentContext());
	}
	CHECK(standIn->world->isCurrentContext());
	selected.reset(); // the one selected before it is next, not the one that stands in
	(void)earlier.world->things();
	CHECK(earlier.world->isCurrentContext());
	standIn.reset();
	CHECK(earlier.world->isCurrentContext());
}

TEST_CASE("RetailObjectWorld: a scope does not select a world loaded at the address of the one selected before it")
{
	World scoped("OnlyScoped"), first("OnlyFirst"), second("OnlySecond");
	std::optional<RetailObjectWorld> slot; // both worlds live in it, one after the other
	std::string error;
	slot.emplace(first.fx.fsys);
	REQUIRE_MESSAGE(slot->load(&error), error);
	std::unique_ptr<World> last;
	{
		auto scope = scoped.world->enterContext();
		slot.reset();
		slot.emplace(second.fx.fsys);
		REQUIRE_MESSAGE(slot->load(&error), error);
		last = std::make_unique<World>("OnlyLast");
	}
	CHECK(last->world->isCurrentContext()); // loaded last, inside the scope: load() leaves it selected
}

TEST_CASE("RetailObjectWorld: scopes that end in another order than they began put every world back in its place")
{
	World a("OnlyA"), b("OnlyB");
	auto c = std::make_unique<World>("OnlyC");
	auto scopeA = a.world->enterContext();
	auto scopeB = b.world->enterContext();
	CHECK(b.world->isCurrentContext());
	scopeA.reset();
	CHECK(b.world->isCurrentContext());
	scopeB.reset();
	CHECK(c->world->isCurrentContext());
	c.reset();
	CHECK(b.world->isCurrentContext());
}

namespace
{
// one rules file that cannot be read while `broken` is set, as on a failing disk: the only kind of error a load does not collect in its report
class FailingArchive : public ArchiveFile
{
public:
	struct Switch
	{
		std::atomic<bool> broken{ false };
		std::atomic<int> failures{ 0 };
	};
	explicit FailingArchive(std::shared_ptr<Switch> s) : m_switch(std::move(s))
	{
		ArchivedFileInfo info;
		info.m_filename = "soundeffects.ini";
		addFile("data\\ini", &info);
	}
	bool readFile(const std::string &, std::vector<std::uint8_t> &out, std::string *) override
	{
		if (m_switch->broken)
		{
			++m_switch->failures;
			throw std::runtime_error("the disk failed");
		}
		out.clear();
		return true;
	}
	std::string getName() const override { return "failing.big"; }
	std::string getPath() const override { return "failing.big"; }

private:
	std::shared_ptr<Switch> m_switch;
};

std::shared_ptr<FailingArchive::Switch> mountFailingArchive(World &w)
{
	auto s = std::make_shared<FailingArchive::Switch>();
	w.fx.fsys.mountArchive(std::make_unique<FailingArchive>(s), "failing.big", true);
	return s;
}
} // namespace

TEST_CASE("RetailObjectWorld: a world whose reload fails inside its scope stays off the thread's stores")
{
	World other("OnlyOther"), played("OnlyPlayed");
	const auto disk = mountFailingArchive(played);
	disk->broken = true;
	{
		auto scope = played.world->enterContext();
		CHECK(played.world->isCurrentContext());
		CHECK_THROWS_AS(played.world->reload(), std::runtime_error);
		CHECK(other.world->isCurrentContext());
	}
	CHECK(disk->failures == 1);
	CHECK(other.world->isCurrentContext());
}

TEST_CASE("RetailObjectWorld background reset: after a failed load by the worker the owner loads the world again, in its place, and the reason is told once")
{
	World other("OnlyOther"), played("OnlyPlayed");
	const auto disk = mountFailingArchive(played);
	std::string error;
	REQUIRE_MESSAGE(played.world->beginGame(&error), error);
	played.world->applyMapIni("maps\\m");
	disk->broken = true;
	played.world->resetAfterGameInBackground();
	played.world->endGame();
	const auto start = std::chrono::steady_clock::now();
	while (disk->failures == 0 && std::chrono::steady_clock::now() - start < std::chrono::seconds(60))
	{
		std::this_thread::yield();
	}
	REQUIRE(disk->failures == 1); // the worker met it
	disk->broken = false;
	CHECK(played.world->takeBackgroundResetError().empty());
	(void)played.world->things();
	CHECK_FALSE(played.world->resetPending());
	CHECK(played.world->isCurrentContext());
	CHECK(played.world->takeBackgroundResetError().find("the disk failed") != std::string::npos);
	CHECK(played.world->takeBackgroundResetError().empty());
}
