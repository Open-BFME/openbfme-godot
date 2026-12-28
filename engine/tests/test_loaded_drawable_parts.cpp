// OpenBFME unit tests. GPL-3.0.
// S-5011: the lasting parts requests of an object's drawable (GameLogic/Object/DrawableParts.h) are kept with the object, saved in its snapshot and sent to the
// drawable of the loaded object. The retail case skips loudly without ROTWK_INSTALL / BFME2_INSTALL.

#include "doctest.h"

#include "LogicTestUtil.h"
#include "StartTestUtil.h"

#include "Common/PlayerTemplate.h"
#include "Common/XferCRC.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "GameClient/ClientEvents.h"
#include "GameClient/Drawable.h"
#include "GameClient/DrawableManager.h"
#include "GameClient/GUI/Skirmish/IniSkirmishSetupSource.h"
#include "GameClient/LiveGame.h"
#include "GameLogic/NewGame/NewGame.h"
#include "GameLogic/Object/DrawableParts.h"
#include "Libraries/WWVegas/WW3D2/assetmgr.h"

#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace
{
const char kKeep[] = "Object Keep\n"
					 "  KindOf = STRUCTURE\n"
					 "  Draw = W3DScriptedModelDraw ModuleTag_Crane\n"
					 "  End\n"
					 "  Body = ActiveBody ModuleTag_Body\n"
					 "    MaxHealth = 500\n"
					 "  End\n"
					 "End\n";

struct HookedWorld : logictest::LogicWorld
{
	ClientEventRecorder recorder;
	HookedWorld() : recorder(*logic)
	{
		const std::string err = w.load(kKeep);
		REQUIRE_MESSAGE(err.empty(), err);
		logic->setClientHooks(&recorder);
	}
	~HookedWorld()
	{
		logic->reset();
		logic->setClientHooks(nullptr);
	}
	Object *keep() { return make("Keep", teamOf("Alice")); }
};

std::vector<std::uint8_t> objectBytes(Object &o)
{
	XferSave s;
	o.xfer(s);
	return s.data();
}

// the parts events a load sends to the object's drawable, in order
std::vector<std::string> sentOnLoad(HookedWorld &w, Object &o)
{
	w.recorder.take();
	w.recorder.loadedObject(o);
	std::vector<std::string> sent;
	for (const ClientEvent &e : w.recorder.take())
	{
		switch (e.kind)
		{
		case ClientEvent::MODEL_FLUSH: sent.push_back("flush"); break;
		case ClientEvent::SHOW_MODULE: sent.push_back("module " + e.name + (e.visible ? " +" : " -")); break;
		case ClientEvent::SHOW_SUB_OBJECT: sent.push_back("sub " + e.name + (e.visible ? " +" : " -") + (e.permanent ? "" : " plain")); break;
		case ClientEvent::UPGRADE_TEXTURE:
			sent.push_back("texture " + e.textureSwap.first + ">" + e.textureSwap.second + " x" + std::to_string(e.textureSwap.excludedSubObjects.size()) + (e.on ? " +" : " -"));
			break;
		default: break;
		}
	}
	return sent;
}
} // namespace

TEST_CASE("S-5011: an object's lasting parts requests go through its snapshot to the loaded object's drawable, after the flush of its model conditions")
{
	HookedWorld w;
	Object *o = w.keep();
	REQUIRE(o);
	CHECK(o->drawableParts() == nullptr);
	const std::vector<std::uint8_t> untouched = objectBytes(*o);
	ClientEventRecorder &hooks = w.recorder;
	const std::uint32_t hash = w.logic->computeStateHash();
	hooks.showSubObject(*o, "BANNER", false, true);
	hooks.showSubObject(*o, "TORCH", false, true);
	hooks.showSubObject(*o, "banner", true, true);  // RW 0x4C3B25: the same record, whatever the case
	hooks.showSubObject(*o, "SMOKE", false, false); // a plain request goes with the render object
	CHECK(hooks.showModule(*o, "ModuleTag_Crane", false, true));
	CHECK_FALSE(hooks.showModule(*o, "moduletag_crane", false, true)); // RW 0x6789B4: no such module
	hooks.upgradeTexture(*o, TextureSwap{ "a.tga", "b.tga", { "SHIELD" } }, true);
	hooks.upgradeTexture(*o, TextureSwap{ "c.tga", "d.tga" }, true);
	hooks.upgradeTexture(*o, TextureSwap{ "C.TGA", "D.TGA" }, false);
	CHECK(w.logic->computeStateHash() == hash); // the client's: no part of the simulation state

	const std::vector<std::uint8_t> bytes = objectBytes(*o);
	// what a load finds in the started game's object: other requests, dropped by it
	o->friend_clearDrawableParts();
	hooks.showSubObject(*o, "OTHER", false, true);
	XferLoad load(bytes);
	o->xfer(load);
	const std::vector<std::string> expected = { "flush", "sub BANNER +", "sub TORCH -", "module ModuleTag_Crane -", "texture a.tga>b.tga x1 +" };
	CHECK(sentOnLoad(w, *o) == expected);
	CHECK(objectBytes(*o) == bytes);

	// a block saved without requests (every older save): none are left of the started game's
	XferLoad older(untouched);
	o->xfer(older);
	CHECK(o->drawableParts() == nullptr);
	CHECK(sentOnLoad(w, *o) == std::vector<std::string>{ "flush" });
	CHECK(objectBytes(*o) == untouched);

	// another drawable for the object starts without the old one's requests
	hooks.showSubObject(*o, "TORCH", false, true);
	hooks.replaceDrawable(*o, o->getTemplate(), false, 0);
	REQUIRE(o->drawableParts() != nullptr);
	CHECK(o->drawableParts()->empty());
}

TEST_CASE("S-5011: parts requests a loaded object's construction left in the queue do not outlive the saved ones; a crc leaves the requests out")
{
	HookedWorld w;
	Object *o = w.keep();
	Object *old = w.keep(); // its block has no requests, as in every older save
	REQUIRE(o);
	REQUIRE(old);
	ClientEventRecorder &hooks = w.recorder;
	auto crc = [&] {
		XferCRC c;
		o->xfer(c);
		return c.getCRC();
	};
	const std::uint32_t before = crc();
	const TextureSwap swap{ "a.tga", "b.tga" };
	hooks.upgradeTexture(*o, swap, true);
	hooks.upgradeTexture(*o, swap, false); // undone in the saved game: an empty list, which the block keeps
	CHECK(crc() == before);
	const std::vector<std::uint8_t> bytes = objectBytes(*o);
	const std::vector<std::uint8_t> oldBytes = objectBytes(*old);
	hooks.take();

	// what the objects' construction asks during the load, before their blocks are read
	hooks.upgradeTexture(*o, swap, true);
	hooks.showSubObject(*o, "TORCH", false, true);
	hooks.showSubObject(*o, "SMOKE", false, false);
	hooks.showSubObject(*old, "TORCH", false, true);
	XferLoad load(bytes);
	o->xfer(load);
	XferLoad oldLoad(oldBytes);
	old->xfer(oldLoad);
	hooks.loadedObjects();
	std::vector<std::string> sent;
	std::vector<ClientEvent> events = hooks.take();
	for (size_t i = 0; i < events.size(); ++i)
	{
		CHECK(events[i].seq == events[0].seq + i); // no gap: the drawables' side counts
		if (events[i].kind == ClientEvent::SHOW_SUB_OBJECT || events[i].kind == ClientEvent::UPGRADE_TEXTURE)
		{
			sent.push_back((events[i].object == o->getID() ? "new " : "old ") + (events[i].name.empty() ? events[i].textureSwap.first : events[i].name));
		}
	}
	CHECK(sent == std::vector<std::string>{ "new SMOKE", "old TORCH" });
	CHECK(objectBytes(*o) == bytes);
	CHECK(events.back().seq + 1 == hooks.recorded());
}

TEST_CASE("S-5011: a snapshot whose object asks for a part or a texture twice, or for more than any game does, is refused by name")
{
	const auto refusal = [](const DrawableParts &saved) -> std::string {
		XferSave s;
		DrawableParts copy = saved;
		copy.xfer(s);
		const std::vector<std::uint8_t> bytes = s.data();
		XferLoad load(bytes);
		DrawableParts loaded;
		try
		{
			loaded.xfer(load);
		}
		catch (const XferException &e)
		{
			return e.what();
		}
		return "";
	};
	DrawableParts p;
	p.parts = { { false, true, "TORCH" }, { true, true, "TORCH" }, { true, false, "torch" } }; // a sub object and two modules: three parts
	p.textures = { TextureSwap{ "a.tga", "b.tga" }, TextureSwap{ "c.tga", "b.tga" } };
	CHECK(refusal(p) == "");
	DrawableParts twice = p;
	twice.parts.push_back({ false, false, "torch" });
	CHECK(refusal(twice).find("twice for the part 'torch'") != std::string::npos);
	twice = p;
	twice.textures.push_back(TextureSwap{ "A.TGA", "d.tga" });
	CHECK(refusal(twice).find("twice for the texture 'A.TGA'") != std::string::npos);

	// the longest list a game keeps loads; it never grows into one that does not
	DrawableParts full;
	for (size_t i = 0; i < DrawableParts::kMaxRequests + 1; ++i)
	{
		full.show(false, "P" + std::to_string(i), false);
		full.upgradeTexture(TextureSwap{ "t" + std::to_string(i), "u" }, true);
	}
	CHECK(full.parts.size() == DrawableParts::kMaxRequests);
	CHECK(full.textures.size() == DrawableParts::kMaxRequests);
	CHECK(refusal(full) == "");
}

namespace
{
struct Game
{
	NewGameStart start{ RandomAlgorithm::ZH_CarryChain };
	std::unique_ptr<ArchiveW3DFileSource> source;
	std::unique_ptr<WW3DAssetManager> assets;
	std::unique_ptr<LiveGame> game;
};

void loadGame(starttest::Shared &s, Game &out)
{
	auto indexOf = [&](const char *name) {
		for (int i = 0; i < s.world->playerTemplates().getPlayerTemplateCount(); ++i)
		{
			if (s.world->playerTemplates().getNthPlayerTemplate(i)->getName() == name)
			{
				return i;
			}
		}
		return -1;
	};
	NewGameMessage m;
	m.game.mapName = "maps/map mp evendim/map mp evendim.map";
	m.game.seed = 5011;
	m.game.startingCash = 1500;
	const char *factions[2] = { "FactionMen", "FactionMordor" };
	for (int i = 0; i < 2; ++i)
	{
		SkirmishGameSlot &slot = m.game.slots[(size_t)i];
		slot.state = i == 0 ? SLOT_PLAYER : SLOT_EASY_AI;
		slot.name = i == 0 ? u"Human" : u"Computer";
		slot.playerTemplate = indexOf(factions[i]);
		slot.startPos = i;
		slot.color = i;
		slot.teamNumber = i;
	}
	static std::vector<MapCacheEntry> cache;
	std::string error;
	if (cache.empty())
	{
		REQUIRE_MESSAGE(IniSkirmishSetupSource::loadMapCache(*s.mount->fs, cache, &error), error);
	}
	REQUIRE_MESSAGE(NewGame::prepareNewGame(m, s.world->playerTemplates(), s.settings, cache, RandomAlgorithm::ZH_CarryChain, out.start, &error), error);
	out.source = std::make_unique<ArchiveW3DFileSource>(*s.mount->fs);
	out.assets = std::make_unique<WW3DAssetManager>(*out.source);
	out.game = std::make_unique<LiveGame>(*s.world, *s.mount->fs, *out.assets, s.options);
	LiveGame::Options o;
	o.start = &out.start;
	REQUIRE_MESSAGE(out.game->load(o, &error), error);
}

// per object with lasting requests: per draw module the hidden sub objects of the asked names, or "off" for a hidden module
std::map<ObjectID, std::vector<std::string>> shownParts(LiveGame &game)
{
	std::map<ObjectID, std::vector<std::string>> out;
	for (Object *o = game.logic().getFirstObject(); o; o = o->getNextObject())
	{
		const DrawableParts *parts = o->drawableParts();
		if (!parts || parts->empty())
		{
			continue;
		}
		const Drawable *d = game.drawables().findByObject(o->getID());
		REQUIRE(d);
		std::vector<std::string> &v = out[o->getID()];
		v.push_back(o->getTemplate()->getName());
		for (const DrawEntry &e : d->entries())
		{
			std::string line = e.tag + (e.moduleHidden ? " off:" : ":");
			for (const DrawableParts::Part &p : parts->parts)
			{
				if (!e.draw || p.module)
				{
					continue;
				}
				const auto frame = e.draw->frame();
				const int i = frame.model ? W3DFindSubObjectByName(*frame.model, p.name) : -1;
				if (i >= 0)
				{
					line += " " + p.name + (e.draw->isSubObjectHidden(i) ? "-" : "+");
				}
			}
			if (e.draw && o->isKindOfName("STRUCTURE")) // (a unit's model is a random one of its state's)
			{
				line += " hidden " + std::to_string(e.draw->hiddenSubObjects().size());
			}
			v.push_back(line);
		}
	}
	return out;
}
} // namespace

TEST_CASE("S-5011 retail: a loaded game's fortress hides the parts its creation script hid, as in the saved game")
{
	OPENBFME_REQUIRE_START(s);
	std::vector<std::uint8_t> bytes;
	std::map<ObjectID, std::vector<std::string>> saved;
	std::string error;
	auto run = [](LiveGame &game, int frames) {
		for (int i = 0; i < frames; ++i)
		{
			REQUIRE(game.advance(0.2) == 1);
		}
		game.drainFrames();
	};
	{
		Game g; // one live game per world (S-3808)
		loadGame(*s, g);
		run(*g.game, 60);
		REQUIRE_MESSAGE(g.game->logic().saveSnapshot(bytes, &error), error);
		saved = shownParts(*g.game);
	}
	const bool fire = std::any_of(saved.begin(), saved.end(), [](const auto &o) {
		return o.second.front() == "MenFortressCitadel" &&
			std::any_of(o.second.begin(), o.second.end(), [](const std::string &l) { return l.find("GBFFLAMING- GBFFLAG-") != std::string::npos; });
	});
	CHECK_MESSAGE(fire, "the saved game's fortress hides its fire and its flag (scripts.lua, OnFortressCreated)");
	Game g;
	loadGame(*s, g);
	REQUIRE_MESSAGE(g.game->loadSnapshot(bytes, &error), error);
	const std::map<ObjectID, std::vector<std::string>> loaded = shownParts(*g.game);
	CHECK(loaded.size() == saved.size());
	for (const auto &o : saved)
	{
		const auto it = loaded.find(o.first);
		REQUIRE_MESSAGE(it != loaded.end(), o.second.front());
		std::string a, b;
		for (const std::string &l : o.second) a += l + "; ";
		for (const std::string &l : it->second) b += l + "; ";
		CHECK_MESSAGE(a == b, "saved " << a << " loaded " << b);
	}
	std::vector<std::uint8_t> again;
	REQUIRE_MESSAGE(g.game->logic().saveSnapshot(again, &error), error);
	CHECK(again == bytes);
}
