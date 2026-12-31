// OpenBFME unit tests. GPL-3.0.
// Lane UBER-MT (docs/UBER.md, "UBER-MT"): the Enhanced logic frame's list passes (GameLogic/ParallelUpdate.h) against the serial ones an Original game keeps:
// the same script played by both runs the same modules and applies the same queued hits in the same order, whatever wakes, joins, leaves or is hit meanwhile.

#include "doctest.h"
#include "LogicTestUtil.h"

#include "Common/JobSystem.h"
#include "Common/StateHash.h"
#include "GameLogic/Damage.h"
#include "GameLogic/Module/DamageModule.h"
#include "GameLogic/Module/LogicModules.h"
#include "GameLogic/ParallelUpdate.h"

using namespace logictest;

namespace
{
struct LogicThreadsGuard
{
	int before = JobSystem::logic().threadCount();
	~LogicThreadsGuard() { JobSystem::logic().setThreadCount(before); }
};

const char kObjects[] =
	"Object Early\n"
	"  Behavior = LifetimeUpdate ModuleTag_L\n"
	"  End\n"
	"End\n"
	"Object Late\n"
	"  Behavior = FlammableUpdate ModuleTag_F\n"
	"  End\n"
	"End\n"
	"Object Both\n"
	"  Behavior = LifetimeUpdate ModuleTag_L\n"
	"  End\n"
	"  Behavior = FlammableUpdate ModuleTag_F\n"
	"  End\n"
	"End\n"
	"Object Link\n"
	"  Body = ActiveBody ModuleTag_B\n"
	"    MaxHealth = 100000\n"
	"    InitialHealth = 100000\n"
	"  End\n"
	"  Behavior = PoisonedBehavior ModuleTag_P\n"
	"  End\n"
	"End\n";

// a script's own dice (not the logic's random stream)
struct Dice
{
	std::uint32_t state;
	std::uint32_t next(std::uint32_t n)
	{
		state = state * 1664525u + 1013904223u;
		return (state >> 16) % n;
	}
};

// a game of `count` objects for `frames` frames: every update wakes other modules (now, later, for good), makes, destroys and strips objects. The log it leaves
std::vector<std::string> playModules(SimulationProfile profile, std::uint32_t seed, int count, int frames, std::uint32_t &hash)
{
	LogicWorld f;
	REQUIRE_MESSAGE(f.loadError.empty(), f.loadError);
	const std::string err = f.w.load(kObjects);
	REQUIRE_MESSAGE(err.empty(), err);
	f.logic->setSimulationProfile(profile);
	Dice dice{ seed };
	const char *names[] = { "Early", "Late", "Both" };
	ObjectID last = INVALID_ID;
	auto act = [&](Object &self, GameLogic &logic) -> UpdateSleepTime {
		for (std::uint32_t k = dice.next(3); k-- > 0;)
		{
			Object *o = logic.findObjectByID(1 + dice.next(last));
			ScriptModule *m = o ? dynamic_cast<ScriptModule *>(o->findModule(dice.next(2) ? "LifetimeUpdate" : "FlammableUpdate")) : nullptr;
			if (m && m->friend_getIndexInLogic() >= 0)
			{
				const std::uint32_t delay = dice.next(5);
				m->wake(delay == 4 ? UPDATE_SLEEP_FOREVER : (UpdateSleepTime)delay); // 0: due in this very pass, when it has not come to it yet
			}
		}
		if (dice.next(40) == 0)
		{
			last = f.make(names[dice.next(3)])->getID();
		}
		if (dice.next(60) == 0)
		{
			if (Object *o = logic.findObjectByID(1 + dice.next(last)))
			{
				logic.destroyObject(o);
			}
		}
		if (dice.next(80) == 0)
		{
			// an object loses its update module in the middle of the pass (the list closes the gap with its last module)
			Object *o = logic.findObjectByID(1 + dice.next(last));
			UpdateModule *m = o && o != &self ? dynamic_cast<UpdateModule *>(o->findModule("LifetimeUpdate")) : nullptr;
			if (m && m->friend_getIndexInLogic() >= 0)
			{
				logic.friend_replaceUpdateModule(m, nullptr);
			}
		}
		const std::uint32_t sleep = dice.next(8);
		return sleep == 7 ? UPDATE_SLEEP_FOREVER : UPDATE_SLEEP(1 + (int)sleep);
	};
	auto early = f.bind("LifetimeUpdate"), late = f.bind("FlammableUpdate");
	early->phase = PHASE_INITIAL; // the list phases 3 and 4 share
	early->update = act;
	late->phase = PHASE_NORMAL;
	late->update = act;
	for (int i = 0; i < count; ++i)
	{
		last = f.make(names[i % 3])->getID();
	}
	for (int i = 0; i < frames; ++i)
	{
		f.logic->runLogicFrame();
	}
	// the scheduler's lists end up the same, module by module
	StateHasher h;
	for (int p = 0; p < PHASE_COUNT; ++p)
	{
		h.addU32((std::uint32_t)f.logic->updateVector(p).size());
		for (const UpdateModule *u : f.logic->updateVector(p))
		{
			h.addU32(u->getObject()->getID());
			h.addU32(u->friend_getNextCallFrame());
			h.addI32(u->friend_getIndexInLogic());
		}
	}
	hash = h.value();
	return f.log.events;
}
} // namespace

TEST_CASE("uber-mt: the pass that goes from one due module to the next runs the same modules in the same order as the walk of the whole list")
{
	LogicThreadsGuard guard;
	for (std::uint32_t seed : { 3u, 77u, 1234u })
	{
		INFO("seed " << seed);
		std::uint32_t serialHash = 0;
		const std::vector<std::string> serial = playModules(SimulationProfile::Faithful, seed, 300, 40, serialHash);
		REQUIRE(serial.size() > 3000u); // tolerance: the script is busy (about 300 modules, an update each few frames), not a count
		for (int threads : { 1, 4 })
		{
			INFO("logic threads " << threads);
			JobSystem::logic().setThreadCount(threads);
			std::uint32_t hash = 0;
			const std::vector<std::string> pooled = playModules(SimulationProfile::Uber, seed, 300, 40, hash);
			CHECK(pooled.size() == serial.size());
			size_t first = 0;
			while (first < serial.size() && first < pooled.size() && serial[first] == pooled[first])
			{
				++first;
			}
			INFO("first difference at event " << first << ": " << (first < serial.size() ? serial[first] : "-") << " / " << (first < pooled.size() ? pooled[first] : "-"));
			CHECK(first == serial.size());
			CHECK(hash == serialHash);
		}
	}
}

namespace
{
// a hit passes on to another object with a delay: one that is due when the pass comes to that object (this frame when it stands behind, else the next)
class PassOn : public BehaviorModule, public DamageModuleInterface
{
public:
	PassOn(Thing *thing, const ModuleData *data, EventLog &log, int count)
		: BehaviorModule(thing, data)
		, m_log(log)
		, m_count(count)
	{
	}
	DamageModuleInterface *getDamage() override { return this; }
	void onDamage(const DamageInfo &info) override
	{
		Object &self = *getObject();
		GameLogic &logic = self.logic();
		m_log.add("hit #" + std::to_string(self.getID()) + " @" + std::to_string(logic.getFrame()) + " " + std::to_string(info.m_input.m_amount));
		const float left = info.m_input.m_amount - 1.0f;
		for (ObjectID step : { 7u, 191u })
		{
			Object *o = left > 0.0f ? logic.findObjectByID(1 + (self.getID() * step + logic.getFrame()) % (ObjectID)m_count) : nullptr;
			if (o)
			{
				DamageInfo next = info;
				next.m_input.m_amount = left;
				next.m_input.m_delay = step == 7u ? 0.5f : 1.5f;
				o->attemptDamage(next);
			}
		}
	}
	void onBodyDamageStateChange(const DamageInfo *, BodyDamageType, BodyDamageType) override {}

private:
	EventLog &m_log;
	int m_count;
};

std::vector<std::string> playHits(SimulationProfile profile)
{
	const int count = 200;
	LogicWorld f;
	REQUIRE_MESSAGE(f.loadError.empty(), f.loadError);
	LogicModules::registerAll(f.w.modules); // the ActiveBody
	f.logic->settings().bodyThresholdsLoaded = true;
	f.logic->settings().unitDamagedThreshold = 0.65f;
	f.logic->settings().unitReallyDamagedThreshold = 0.4f;
	const std::string err = f.w.load(kObjects);
	REQUIRE_MESSAGE(err.empty(), err);
	f.logic->setSimulationProfile(profile);
	f.w.modules.bindModuleProc("PoisonedBehavior", MODULETYPE_BEHAVIOR, [&f, count](Thing *t, const ModuleData *d, const ModuleFactory::ModuleTemplate &) {
		return std::unique_ptr<Module>(new PassOn(t, d, f.log, count));
	});
	for (int i = 0; i < count; ++i)
	{
		f.make("Link");
	}
	DamageInfo first;
	first.m_input.m_amount = 9.0f;
	first.m_input.m_damageType = DAMAGE_UNRESISTABLE;
	first.m_input.m_delay = 0.5f;
	for (ObjectID id : { 5u, 60u, 199u })
	{
		DamageInfo hit = first;
		Object *o = f.logic->findObjectByID(id);
		REQUIRE(o != nullptr);
		o->attemptDamage(hit);
		REQUIRE(o->pendingDamageCount() == 1u);
		REQUIRE_FALSE(o->isEffectivelyDead());
		REQUIRE(dynamic_cast<PassOn *>(o->findModule("PoisonedBehavior")) != nullptr);
		REQUIRE(o->getBodyModule() != nullptr);
		REQUIRE(o->getBodyModule()->getHealth() == 100000.0f);
	}
	for (int i = 0; i < 20; ++i)
	{
		f.logic->runLogicFrame();
		f.log.add("frame");
	}
	return f.log.events;
}
} // namespace

TEST_CASE("uber-mt: queued hits apply in the object list's order, one queued during the pass included when the pass has not come to its object yet")
{
	LogicThreadsGuard guard;
	const std::vector<std::string> serial = playHits(SimulationProfile::Faithful);
	REQUIRE(serial.size() > 500u); // tolerance: the hits spread (two for each, nine rounds), not a count
	for (int threads : { 1, 4 })
	{
		INFO("logic threads " << threads);
		JobSystem::logic().setThreadCount(threads);
		CHECK(playHits(SimulationProfile::Uber) == serial);
	}
}
