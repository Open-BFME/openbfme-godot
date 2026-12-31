#include "doctest.h"
#include "GameClient/ParticleBoneFollow.h"

TEST_CASE("A stationary model effect cannot stop an animation's jaw effects from following")
{
	using namespace ParticleBoneFollow;
	std::vector<Record> trackers(6);
	for (size_t i = 0; i < trackers.size(); ++i)
	{
		trackers[i].system = static_cast<FXParticleSystem::ParticleSystemID>(i + 1);
		trackers[i].entry = i == 0 ? 0 : 1;
	}
	trackers[1].followBone = true;
	trackers[3].followBone = true;
	trackers[5].followBone = true;
	orderNewTrackers(trackers, 1);
	std::vector<unsigned> systems;
	for (const auto &record : trackers) systems.push_back(record.system);
	CHECK(systems == std::vector<unsigned>{ 1, 6, 4, 2, 3, 5 });
	CHECK(trackers[0].entry == 0);
	CHECK(trackers[3].followBone);
	CHECK_FALSE(trackers[4].followBone);
}
