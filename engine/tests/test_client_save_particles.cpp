// OpenBFME unit tests. GPL-3.0.
// The particle systems of a save (ParticleSystemManager::savedSystems / restoreSystem, ClientSaveState version 2): a system comes back without particles and
// goes on emitting where it was (RW 0x5F88C6, 0x5FA976). The retail case SKIPs without ROTWK_INSTALL / BFME2_INSTALL; the way through GameWorld's save and
// load is godot/tests/particle_save_test.gd.

#include "FxTestUtil.h"
#include "HudTestUtil.h"

#include "GameClient/FXPlayback.h"
#include "GameClient/LiveFX.h"
#include "GameClient/LogicSnapshot.h"
#include "GameLogic/Object/Object.h"

#include <limits>
#include <string>
#include <vector>

using namespace fxtest;

namespace
{
// a master with a slave, a wind and an event; a system of three frames; a parent whose particles each carry a system
std::string testSystems()
{
	return systemText("Slave", "    Lifetime = 4 4\n    BurstCount = 1 1\n    BurstDelay = 2 2\n    SlavePosOffset = X:5 Y:6 Z:7\n", kPointOrtho)
		+ systemText("Master", "    Lifetime = 4 4\n    SystemLifetime = 40\n    BurstCount = 2 2\n    BurstDelay = 3 3\n    StartSizeRate = 1 1\n    SlaveSystem = Slave\n",
			std::string(kPointOrtho) + "  Wind = DefaultWind\n    WindMotion = PingPong\n    WindAngleChangeMin = 0.1\n    WindAngleChangeMax = 0.2\n    WindPingPongStartAngleMin = 0\n"
				"    WindPingPongStartAngleMax = 1\n    WindPingPongEndAngleMin = 5\n    WindPingPongEndAngleMax = 6\n  End\n"
				"  Event = LifeEvent\n    EventTime = 25 25\n    EventFX = FX_Late\n    PerParticle = No\n    KillAfterEvent = No\n  End\n")
		+ systemText("Late", "    Lifetime = 2 2\n    InitialDelay = 30 30\n    BurstCount = 1 1\n    BurstDelay = 0 0\n", kPointOrtho)
		+ systemText("Child", "    Lifetime = 9 9\n    BurstCount = 1 1\n    BurstDelay = 0 0\n", kPointOrtho)
		+ systemText("Parent", "    Lifetime = 9 9\n    BurstCount = 1 1\n    BurstDelay = 3 3\n    PerParticleAttachedSystem = Child\n", kPointOrtho);
}

bool everyObject(std::uint32_t) { return true; }

ClientSaveState stateOf(const ParticleSystemManager &m)
{
	ClientSaveState s;
	for (const auto &system : m.savedSystems(everyObject))
	{
		s.systems.push_back(system.second);
	}
	return s;
}

ClientSaveState reread(const ClientSaveState &s)
{
	ClientSaveState out;
	std::string error;
	REQUIRE_MESSAGE(ClientSaveState::parse(s.encode(), out, &error), error);
	return out;
}

std::string refusal(const ClientSaveState &s)
{
	ClientSaveState out;
	std::string error;
	CHECK_FALSE(ClientSaveState::parse(s.encode(), out, &error));
	return error;
}

std::vector<ParticleSystemID> restoreAll(ParticleSystemManager &m, const ClientSaveState &s)
{
	std::vector<ParticleSystemID> ids;
	for (const ClientSaveState::System &system : s.systems)
	{
		const std::string why = m.whyNotRestored(system);
		REQUIRE_MESSAGE(why.empty(), why);
		ids.push_back(m.restoreSystem(system, system.slave ? ids[system.slave - 1] : 0));
	}
	return ids;
}

// the systems' names in the manager's order
std::string names(const ParticleSystemManager &m)
{
	std::string out;
	m.forEachSystem([&](const ParticleSystem &s) { out += s.getTemplate().getName() + (s.isDestroyed() ? "(destroyed) " : " "); });
	return out;
}
} // namespace

TEST_CASE("client save particles: a system with its slave, wind and event comes back without particles and goes on as the one that was not saved")
{
	Sim played(testSystems());
	played.env.fxLists.insert("FX_Late");
	played.env.frame = 500;
	const ParticleSystemID master = played.spawn("Master");
	const ParticleSystemID late = played.spawn("Late");
	played.mgr->findParticleSystemByID(master)->setPosition(Coord3D{ 100.0f, 50.0f, 3.0f });
	played.mgr->findParticleSystemByID(master)->setTarget(Coord3D{ 1.0f, 2.0f, 3.0f });
	for (int i = 0; i < 10; ++i)
	{
		played.step();
	}
	REQUIRE(played.mgr->particleCount() > 0u); // tolerance: only that some are alive; the systems are compared exactly
	const ClientSaveState saved = reread(stateOf(*played.mgr));
	REQUIRE(saved.systems.size() == 3u);
	CHECK(saved.systems[0].thing == "Slave");
	CHECK(saved.systems[1].thing == "Master");
	CHECK(saved.systems[1].slave == 1u);
	CHECK(saved.systems[1].age == 10u);
	CHECK(saved.systems[1].lifetimeLeft == 30u);
	CHECK_FALSE(saved.systems[1].forever);
	CHECK(saved.systems[1].hasTarget);
	CHECK(saved.systems[1].local[3] == 100.0f);
	REQUIRE(saved.systems[1].events.size() == 1u);
	CHECK(saved.systems[1].events[0].time == 25u);
	CHECK(saved.systems[1].events[0].armed);
	CHECK(saved.systems[2].initialDelayLeft == 20u);

	Sim loaded(testSystems(), 99); // another client stream and a client frame that starts again, as in a new process
	loaded.env.fxLists.insert("FX_Late");
	loaded.env.frame = 2;
	const std::vector<ParticleSystemID> ids = restoreAll(*loaded.mgr, saved);
	CHECK(names(*loaded.mgr) == "Slave Master Late ");
	CHECK(loaded.mgr->particleCount() == 0u);
	CHECK(loaded.mgr->findParticleSystemByID(ids[1])->slaveID() == ids[0]);
	CHECK(loaded.mgr->findParticleSystemByID(ids[0])->masterID() == ids[1]);
	CHECK(stateOf(*loaded.mgr).encode() == saved.encode()); // every field
	int emitted = -1;
	for (int frame = 11; frame <= 60; ++frame)
	{
		CAPTURE(frame);
		played.step();
		loaded.step();
		for (const auto &pair : { std::make_pair(master + 1, ids[0]), std::make_pair(master, ids[1]), std::make_pair(late, ids[2]) })
		{
			const ParticleSystem *a = played.mgr->findParticleSystemByID(pair.first), *b = loaded.mgr->findParticleSystemByID(pair.second);
			if (frame > 14) // the particles alive at the save (lifetime 4) are gone
			{
				REQUIRE((a != nullptr) == (b != nullptr));
				CHECK((a ? a->particleCount() : 0u) == (b ? b->particleCount() : 0u));
			}
			if (a && b)
			{
				CHECK(a->burstDelayLeft() == b->burstDelayLeft());
				CHECK(a->systemLifetimeLeft() == b->systemLifetimeLeft());
				CHECK(a->initialDelayLeft() == b->initialDelayLeft());
			}
		}
		if (emitted < 0 && loaded.mgr->particleCount() > 0)
		{
			emitted = frame;
			REQUIRE(loaded.particles(ids[1]).size() == 2u);
			CHECK(loaded.particles(ids[1])[0]->emitterPos.x == 100.0f);
		}
		CHECK(played.env.plays.size() == loaded.env.plays.size()); // the event fires in the same frame, at the same place
	}
	CHECK(emitted == 13); // bursts at the steps 1, 5, 9, 13
	REQUIRE(loaded.env.plays.size() == 1u);
	CHECK(loaded.env.plays[0].second.x == 100.0f);
	CHECK(loaded.mgr->findParticleSystemByID(ids[1]) == nullptr); // its 40 frames are over
}

TEST_CASE("client save particles: a cylinder volume goes on with the radius it had grown to, not the template's (RW 0x9686E2)")
{
	const std::string text = systemText("Spread", "    Lifetime = 4 4\n    BurstCount = 1 1\n    BurstDelay = 0 0\n",
		"  EmissionVolume = CylinderEmissionVolume\n    Radius = 3\n    RadiusRate = 2\n  End\n  EmissionVelocity = OrthoEmissionVelocity\n  End\n");
	Sim played(text);
	played.spawn("Spread");
	for (int i = 0; i < 5; ++i)
	{
		played.step();
	}
	const ClientSaveState saved = reread(stateOf(*played.mgr));
	REQUIRE(saved.systems.size() == 1u);
	CHECK(saved.systems[0].cylinderRadius == 13.0f);

	Sim loaded(text);
	restoreAll(*loaded.mgr, saved);
	for (Sim *sim : { &played, &loaded })
	{
		for (const float radius : { 13.0f, 15.0f })
		{
			CAPTURE(radius);
			sim->env.rng.calls.clear();
			sim->step();
			REQUIRE(sim->env.rng.calls.size() > 2u); // tolerance: the burst count, the angle, then the radius
			CHECK(sim->env.rng.calls[2].hi == radius);
		}
	}
}

TEST_CASE("client save particles: a destroyed system, one its owner makes again, one that follows a particle and one of an object that is gone are not saved")
{
	Sim sim(testSystems());
	sim.env.objectId = 7;
	const ParticleSystemID gone = sim.spawn("Master"), own = sim.spawn("Master"), parent = sim.spawn("Parent"), attached = sim.spawn("Master");
	sim.mgr->findParticleSystemByID(own)->setSaveable(false);
	sim.mgr->findParticleSystemByID(attached)->attachToObject(7);
	sim.step();
	REQUIRE(names(*sim.mgr) == "Slave Master Slave Master Parent Slave Master Child ");
	sim.mgr->destroyParticleSystemByID(gone);
	const auto saved = sim.mgr->savedSystems([](std::uint32_t id) { return id == 7u; });
	REQUIRE(saved.size() == 3u); // the slaves go with their masters
	CHECK(saved[0].first == parent);
	CHECK(saved[1].second.thing == "Slave");
	CHECK(saved[2].first == attached);
	CHECK(saved[2].second.slave == 2u);
	CHECK(saved[2].second.object == 7u);
	CHECK(sim.mgr->savedSystems([](std::uint32_t) { return false; }).size() == 1u);

	ClientSaveState::System odd = saved[0].second;
	odd.thing = "NoSuch";
	CHECK(sim.mgr->restoreSystem(odd, 0) == 0u);
	CHECK(sim.mgr->whyNotRestored(odd) == "no such template");
	odd.thing = "Master";
	CHECK(sim.mgr->restoreSystem(odd, 0) == 0u);
	CHECK(sim.mgr->whyNotRestored(odd) == "its template has 1 events, not 0");
}

TEST_CASE("client save particles: a slave that is not one before or is another's, a value that is no number, a slot without an object or taken twice are refused; "
		  "version 1 has none")
{
	Sim sim(testSystems());
	sim.spawn("Master");
	sim.spawn("Master");
	sim.step();
	const ClientSaveState good = reread(stateOf(*sim.mgr));
	REQUIRE(good.systems.size() == 4u);
	ClientSaveState s = good;
	s.systems[1].slave = 2;
	CHECK(refusal(s) == "particle system 1 has the slave 2, which is not one before it or is another's");
	s = good;
	s.systems[3].slave = 1;
	CHECK(refusal(s) == "particle system 3 has the slave 1, which is not one before it or is another's");
	s = good;
	s.systems[0].thing.clear();
	CHECK(refusal(s) == "particle system 0 names no template");
	const float bad = std::numeric_limits<float>::quiet_NaN();
	for (int field = 0; field < 8; ++field)
	{
		CAPTURE(field);
		s = good;
		ClientSaveState::System &x = s.systems[2];
		float *const values[] = { &x.local[11], &x.transform[0], &x.pos[1], &x.lastPos[2], &x.sizeBonus, &x.target[0], &x.wind[3], &x.cylinderRadius };
		*values[field] = bad;
		CHECK(refusal(s) == "particle system 2 has a value that is not a finite number");
	}
	for (int field = 0; field < 5; ++field)
	{
		CAPTURE(field);
		s = good;
		ClientSaveState::System &x = s.systems[2];
		float *const values[] = { &x.local[11], &x.transform[3], &x.pos[1], &x.lastPos[2], &x.target[0] };
		*values[field] = -1.0e30f;
		CHECK(refusal(s) == "particle system 2 is more than 1e7 away");
		*values[field] = -1.0e7f;
		CHECK(reread(s).systems.size() == 4u);
	}
	s.systems.assign(64, good.systems[0]);
	for (std::uint32_t i = 0; i < 64; ++i)
	{
		s.systems[i].slave = i;
	}
	CHECK(reread(s).systems.size() == 64u);
	s.systems.push_back(good.systems[0]);
	s.systems.back().slave = 64;
	CHECK(refusal(s) == "particle system 64 has a chain of more than 64 slaves");
	s = good;
	s.systems[1].hasSlot = true;
	s.systems[1].slot = 4;
	CHECK(refusal(s) == "particle system 1 has a slot of no object or one that is taken (object 0, slot 4)");
	s.systems[1].object = s.systems[3].object = 9;
	CHECK(reread(s).systems[1].slot == 4u);
	s.systems[3].hasSlot = true;
	s.systems[3].slot = 4;
	CHECK(refusal(s) == "particle system 3 has a slot of no object or one that is taken (object 9, slot 4)");

	const std::vector<std::uint8_t> bytes = good.encode();
	for (size_t n = 1; n < bytes.size(); ++n)
	{
		ClientSaveState out;
		std::string error;
		REQUIRE_FALSE(ClientSaveState::parse(std::vector<std::uint8_t>(bytes.begin(), bytes.begin() + (std::ptrdiff_t)n), out, &error));
		REQUIRE(error == "it ends early");
	}
	// version 1 (the buffs only): the version, no buffs
	ClientSaveState out;
	std::string error;
	REQUIRE_MESSAGE(ClientSaveState::parse({ 1, 0, 0, 0, 0, 0, 0, 0 }, out, &error), error);
	CHECK(out.empty());
}

TEST_CASE("client save particles: a place far outside the map, as a loaded system's transform can make one, is a shrouded cell")
{
	ShroudView v;
	v.localPlayer = 0;
	v.countX = 3;
	v.countY = 2;
	v.cellSize = 10.0f;
	v.originX = -10.0f;
	v.status.assign(6, (std::uint8_t)CELLSHROUD_CLEAR);
	CHECK(v.statusAt(-10.0f, 0.0f) == CELLSHROUD_CLEAR);
	CHECK(v.statusAt(19.9f, 19.9f) == CELLSHROUD_CLEAR);
	const float distant = 1.0e21f, inf = std::numeric_limits<float>::infinity();
	for (float x : { -10.1f, 20.0f, 1.0e10f, distant, -distant, inf, -inf, std::numeric_limits<float>::quiet_NaN() })
	{
		CAPTURE(x);
		CHECK(v.statusAt(x, 5.0f) == CELLSHROUD_SHROUDED);
	}
	CHECK(v.statusAt(5.0f, -0.1f) == CELLSHROUD_SHROUDED);
	CHECK(v.statusAt(5.0f, 20.0f) == CELLSHROUD_SHROUDED);
	CHECK(v.statusAt(5.0f, distant) == CELLSHROUD_SHROUDED);
}

TEST_CASE("client save particles retail: LiveFX gives a building's damage smoke back in its slot, where its repair still ends it, and leaves out by name what has no "
		  "object")
{
	if (!hudtest::haveWorld("client save particles"))
	{
		return;
	}
	hudtest::SharedWorld &s = hudtest::shared();
	hudtest::Rig rig(s, "map mp fall back 4p", "FactionMen");
	FXPlayback playback(*s.mount->fs, RandomAlgorithm::RotWK_GameDat_LCG);
	REQUIRE(playback.loadRetailData().empty());
	LiveFX fx(*rig.game, playback);
	const auto context = s.world->enterContext();
	std::string error;
	Object *o = rig.game->createObject("GondorFighter", rig.index(), Coord3D{ 600.0f, 600.0f, 0.0f }, 0.0f, &error);
	REQUIRE_MESSAGE(o, error);
	fx.discardPending();
	const std::string smoke = "FireBuildingLarge";
	REQUIRE(playback.particleTemplates().findTemplate(smoke) != nullptr);
	FXEvent e = FXEventLog::objectEvent(FXEvent::ATTACH_PARTICLE_SYSTEM, "test", rig.logic().getFrame(), smoke, *o);
	e.position = Coord3D{ 1.0f, 2.0f, 30.0f };
	e.slot = 5;
	fx.onFXEvent(e);
	REQUIRE(fx.pendingEvents() == 1u);
	const ClientSaveState saved = reread(fx.saveClientState()); // it plays what was queued
	CHECK(fx.pendingEvents() == 0u);
	REQUIRE(saved.systems.size() == 3u); // two slaves, one the other's, before their master
	CHECK(saved.systems[1].slave == 1u);
	CHECK_FALSE(saved.systems[1].hasSlot);
	const ClientSaveState::System &master = saved.systems[2];
	CHECK(master.thing == smoke);
	CHECK(master.slave == 2u);
	CHECK(master.object == o->getID());
	CHECK(master.hasSlot);
	CHECK(master.slot == 5u);

	FXPlayback again(*s.mount->fs, RandomAlgorithm::RotWK_GameDat_LCG);
	REQUIRE(again.loadRetailData().empty());
	LiveFX other(*rig.game, again);
	other.discardPending();
	other.onFXEvent(e); // what the loaded drawables queued had played before the save
	CHECK(other.loadClientState(saved).empty());
	CHECK(other.pendingEvents() == 0u);
	CHECK(again.particles().systemCount() == 3u);
	CHECK(other.saveClientState().encode() == saved.encode());
	e.kind = FXEvent::DESTROY_PARTICLE_SYSTEM;
	other.onFXEvent(e);
	CHECK(other.saveClientState().empty()); // a repair in the frames just run: its fire is not in the save
	CHECK(other.stats().transitionSystemsDestroyed == 1ull);
	again.step();
	CHECK(again.particles().systemCount() == 0u);

	ClientSaveState odd = saved;
	odd.systems[2].object = 900000;
	CHECK(other.loadClientState(odd) == std::vector<std::string>{ "the saved particle system " + smoke + " of object 900000: no such object" });
	CHECK(again.particles().systemCount() == 0u); // its slaves are not made at all: a due event of one would still play
	odd = saved;
	odd.systems[2].thing = "NoSuchSystem";
	CHECK(other.loadClientState(odd)
		== std::vector<std::string>{ "the saved particle system NoSuchSystem of object " + std::to_string((unsigned)o->getID()) + ": no such template" });

	// a value no reader takes: the save goes without the particle systems, named, and still loads
	odd = saved;
	odd.systems[2].wind[0] = std::numeric_limits<float>::quiet_NaN();
	CHECK(other.loadClientState(odd).empty());
	std::string notSaved;
	CHECK(other.saveClientState(&notSaved).empty());
	CHECK(notSaved == "the particle systems are not saved: particle system 2 has a value that is not a finite number");
}
