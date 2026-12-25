// OpenBFME unit tests. GPL-3.0.
// The per-frame walks a battle of thousands of soldiers makes on the client job pool give what the walks over every object gave: the radar's attacked
// objects, the footstep manager's sounds and lists, the icons over units; and BitFlags::testForAll is the retail popcount's answer.
#include "doctest.h"
#include "HudTestUtil.h"

#include "Common/Audio/AudioAssetCache.h"
#include "Common/Audio/SimulatedAudioDevice.h"
#include "Common/Audio/GameAudio.h"
#include "Common/BitFlags.h"
#include "Common/INI.h"
#include "Common/JobSystem.h"
#include "Common/ModelState.h"
#include "GameClient/AnimationSoundClientBehavior.h"
#include "GameClient/CameraSettings.h"
#include "GameClient/Drawable.h"
#include "GameClient/DrawableIconUI.h"
#include "GameClient/DrawableManager.h"
#include "GameClient/GameTextTableSource.h"
#include "GameClient/GUI/Image.h"
#include "GameClient/GUI/ShellServices.h"
#include "GameClient/InGameHud.h"
#include "GameClient/LiveGameAudio.h"
#include "GameClient/Radar.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameMessage.h"
#include "GameLogic/Object/ExperienceTracker.h"
#include "GameLogic/Object/Object.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <random>
#include <string>
#include <vector>

namespace
{
// `rows` x 8 hordes a side, in reach of each other
void armies(hudtest::Rig &rig, int rows, float gap)
{
	Player *enemy = rig.game->players().findPlayerWithName("Player_2");
	REQUIRE(enemy != nullptr);
	std::string err;
	std::vector<ObjectID> side[2];
	const int player[2] = { rig.local->getPlayerIndex(), enemy->getPlayerIndex() };
	for (int r = 0; r < rows; ++r)
	{
		for (int c = 0; c < 8; ++c)
		{
			for (int s = 0; s < 2; ++s)
			{
				const float y = s == 0 ? 1300.0f - 60.0f * (float)r : 1300.0f + gap + 60.0f * (float)r;
				Object *o = rig.game->createObject(s == 0 ? "GondorFighterHorde" : "MordorFighterHorde", player[s], Coord3D{ 1000.0f + 90.0f * (float)c, y, 0 },
					s == 0 ? 1.57f : -1.57f, &err);
				REQUIRE_MESSAGE(o, err);
				side[s].push_back(o->getID());
			}
		}
	}
	for (int s = 0; s < 2; ++s)
	{
		GameMessage select(MSG_CREATE_SELECTED_GROUP, player[s]);
		select.appendBooleanArgument(true);
		for (ObjectID id : side[s])
		{
			select.appendObjectIDArgument(id);
		}
		rig.game->commands().append(select);
		GameMessage move(MSG_DO_ATTACKMOVETO, player[s]);
		move.appendLocationArgument(Coord3D{ 1315.0f, 1300.0f + gap * 0.5f, 0 });
		rig.game->commands().append(move);
	}
}

// the objects with an attack frame as the object list has them
std::vector<Object *> attackedInList(const GameLogic &logic)
{
	std::vector<Object *> out;
	for (Object *o = logic.getFirstObject(); o; o = o->getNextObject())
	{
		if (o->radarAttackFrame() != 0xFFFFFFFFu)
		{
			out.push_back(o);
		}
	}
	return out;
}

struct FootstepRun
{
	std::vector<std::string> sounds;         // every request, in order
	std::vector<std::uint64_t> stats;        // the manager's counters after every client frame
	std::vector<std::uint32_t> listOwners;   // the drawables of the dirty and the clean list after every client frame
	std::uint64_t played = 0;
};

FootstepRun footsteps(size_t parallelMinimum)
{
	FootstepRun out;
	hudtest::Rig rig(hudtest::shared());
	AudioAssetCache cache(hudtest::shared().mount->fs.get(), 32u << 20);
	SimulatedAudioDevice device(&cache);
	AudioManager audio(const_cast<AudioIniState &>(hudtest::shared().world->audio()), cache, device, RandomAlgorithm::ZH_CarryChain, 3);
	audio.enableEventLog(true);
	LiveGameAudio att(*rig.game, audio);
	AnimationSoundModuleManager &steps = rig.game->drawables().animationSounds();
	steps.setParallelMinimum(parallelMinimum);
	armies(rig, 1, 150.0f);
	double t = 0.0;
	for (int f = 0; f < 60; ++f)
	{
		rig.logic().runLogicFrame();
		for (int c = 0; c < 6; ++c)
		{
			// the listener moves, so modules go out of range and come back
			audio.setListenerPosition(Coord3D{ 1000.0f + 40.0f * (float)(f % 30), 1350.0f, 60.0f }, Coord3D{ 0.0f, 1.0f, 0.0f });
			rig.game->refreshClient(1000.0 / 30.0, (double)c / 6.0);
			t += 1000.0 / 30.0;
			device.setTime(t);
			audio.update(t);
			const AnimationSoundModuleManager::Stats &s = steps.stats();
			out.stats.insert(out.stats.end(), { s.updates, s.moduleUpdates, s.played, s.refused, s.cleaned, s.redirtied });
			std::map<const void *, std::uint32_t> owner;
			for (size_t id = 1; id < rig.game->drawables().slotCount(); ++id)
			{
				if (const Drawable *d = rig.game->drawables().find((DrawableID)id))
				{
					for (const auto &m : d->clientModules())
					{
						owner[m.get()] = (std::uint32_t)id;
					}
				}
			}
			for (bool dirty : { true, false })
			{
				for (const AnimationSoundClientBehavior *m : steps.listOrder(dirty))
				{
					out.listOwners.push_back(owner[m]);
				}
				out.listOwners.push_back(0xFFFFFFFFu);
			}
		}
	}
	out.played = steps.stats().played;
	for (const AudioLogEntry &e : audio.takeEventLog())
	{
		out.sounds.push_back(e.event + "/" + std::to_string(e.drawableId) + "/" + std::to_string(e.objectId));
	}
	return out;
}
} // namespace

TEST_CASE("huge battle: BitFlags::testForAll is the popcount of (~this & that) == 0 for any two masks")
{
	std::mt19937 rng(7);
	int all = 0;
	for (int i = 0; i < 20000; ++i)
	{
		ModelConditionFlags have, want;
		for (int k = 0; k < 40; ++k)
		{
			have.set((int)(rng() % ModelConditionFlags::NUM_BITS));
		}
		for (int k = (int)(rng() % 4); k > 0; --k)
		{
			const int bit = (int)(rng() % ModelConditionFlags::NUM_BITS);
			if (rng() % 3 || have.test(bit))
			{
				want.set(bit);
			}
		}
		REQUIRE(have.testForAll(want) == (have.countInverseIntersection(want) == 0));
		all += have.testForAll(want) ? 1 : 0;
	}
	CHECK(all > 1000); // tolerance: only that both answers occur often; each is compared exactly above
	CHECK(all < 19000); // tolerance: as above
}

TEST_CASE("huge battle retail: the radar finds the attacked objects of more than 1024 on the job pool, in the object list's order, every frame of a fight")
{
	if (!hudtest::haveWorld("huge battle radar"))
	{
		return;
	}
	hudtest::SharedWorld &shared = hudtest::shared();
	hudtest::Rig rig(shared);
	RecordingShellServices services;
	InGameHud hud(InGameHud::Config{ *rig.game, *shared.world, *shared.mount->fs, services, rig.view, shared.mouse, shared.meta, nullptr });
	armies(rig, 5, 60.0f);
	Radar &radar = hud.radar();
	size_t most = 0;
	for (int f = 0; f < 60; ++f)
	{
		rig.logic().runLogicFrame();
		const std::vector<Object *> walked = attackedInList(rig.logic());
		REQUIRE(radar.objectsAttacked(rig.logic()) == walked);
		most = std::max(most, walked.size());
	}
	CHECK(rig.logic().getObjectCount() > 1024); // tolerance: only that the fight is big enough for the job pool's path; the results are compared exactly above
	CHECK(most > 50); // tolerance: only that the fight had attacked objects to find

	// a siege tower makes its crew while it is created, so the list has the crew (the higher ids) before the tower: hit together, they keep that order
	std::string err;
	Object *tower = rig.game->createObject("MordorSiegeTower", rig.local->getPlayerIndex(), Coord3D{ 2400.0f, 900.0f, 0 }, 0.0f, &err);
	REQUIRE_MESSAGE(tower, err);
	std::vector<Object *> group{ tower };
	for (Object *o = rig.logic().getLastObject(); o && o->getID() >= tower->getID(); o = o->getPrevObject())
	{
		if (o != tower)
		{
			group.push_back(o);
		}
	}
	REQUIRE(group.size() > 1); // tolerance: only that the tower brought a crew
	REQUIRE(rig.logic().getLastObject() == tower);
	for (Object *o : group)
	{
		DamageInfo hit;
		hit.m_input.m_sourcePlayerMask = 1u << rig.game->players().findPlayerWithName("Player_2")->getPlayerIndex();
		hit.m_input.m_damageType = DAMAGE_UNRESISTABLE;
		hit.m_input.m_amount = 1.0f;
		o->attemptDamage(hit);
	}
	const std::vector<Object *> walked = attackedInList(rig.logic());
	const auto ofGroup = std::count_if(walked.begin(), walked.end(), [&](Object *o) { return std::find(group.begin(), group.end(), o) != group.end(); });
	REQUIRE((size_t)ofGroup == group.size());
	REQUIRE(walked.back() == tower);
	CHECK(radar.objectsAttacked(rig.logic()) == walked);
}

TEST_CASE("huge battle retail: the icons over more than 1024 drawables are the same with 1 client thread and with many: the veterancy marks need the world's level store, which the pool's threads have not")
{
	if (!hudtest::haveWorld("huge battle icons"))
	{
		return;
	}
	hudtest::SharedWorld &shared = hudtest::shared();
	hudtest::Rig rig(shared);
	armies(rig, 5, 60.0f);
	rig.game->advance(0.2);
	GameTextTableSource text;
	MappedImageCollection images;
	INIEnvironment imageEnv;
	CameraSettings gd;
	std::string error;
	REQUIRE_MESSAGE(text.table.loadRetail(*shared.mount->fs, &error), error);
	imageEnv.fileSystem = shared.mount->fs.get();
	images.registerBlocks(imageEnv.blocks);
	INI ini(imageEnv);
	ini.loadDirectory("Data\\INI\\MappedImages", true, INI_LOAD_OVERWRITE);
	REQUIRE_MESSAGE(CameraSettings::load(*shared.mount->fs, gd, &error), error);
	REQUIRE(gd.haveVeterancyPipFilter);
	IconUISettings settings;
	settings.showObjectHealth = gd.showObjectHealth;
	settings.veterancyFilter = &gd.veterancyPipFilter;
	settings.images = &images;
	settings.text = &text;
	settings.zoom = 1.0f;
	const Object *first = nullptr;
	for (Object *o = rig.logic().getFirstObject(); o; o = o->getNextObject())
	{
		if (o->getTemplate()->getName() == "GondorFighterHorde" && o->getExperienceTracker())
		{
			o->getExperienceTracker()->gainLevels(2, false);
			first = first ? first : o;
		}
	}
	REQUIRE(first);
	rig.game->advance(0.2);
	const Coord3D &at = *first->getPosition();
	rig.view.set(Coord3D{ at.x, at.y - 300.0f, at.z + 400.0f }, at);
	REQUIRE(rig.game->drawables().slotCount() > 1024); // tolerance: only that the job pool's path runs
	DrawableIconUI ui;
	const auto marks = [&] {
		std::vector<IconUIOp> ops;
		const auto worldContext = shared.world->enterContext();
		ui.build(rig.game->logic(), rig.game->drawables(), rig.view, settings, {}, 0, ops);
		std::vector<std::string> out;
		for (const IconUIOp &op : ops)
		{
			out.push_back(std::to_string(op.object) + " " + op.image + " " + std::to_string(op.x) + " " + std::to_string(op.y));
		}
		return out;
	};
	const int before = JobSystem::client().threadCount();
	JobSystem::client().setThreadCount(1);
	const std::vector<std::string> one = marks();
	CHECK(one.size() >= 6); // tolerance: only that marks are in view; the lists are compared exactly below
	JobSystem::client().setThreadCount(8);
	int different = 0;
	for (int i = 0; i < 50; ++i)
	{
		different += marks() == one ? 0 : 1;
	}
	JobSystem::client().setThreadCount(before);
	CHECK(different == 0);
}

TEST_CASE("huge battle retail: the footstep manager asks its modules on the job pool and plays the same sounds, keeps the same lists and counts, as one by one")
{
	if (!hudtest::haveWorld("huge battle footsteps"))
	{
		return;
	}
	const FootstepRun one = footsteps((size_t)-1), pool = footsteps(1);
	CHECK(one.played > 0); // tolerance: only that footsteps played; the runs are compared exactly below
	CHECK(one.sounds.size() > 20); // tolerance: as above
	CHECK(one.sounds == pool.sounds);
	CHECK(one.stats == pool.stats);
	CHECK(one.listOwners == pool.listOwners);
}
