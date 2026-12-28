// OpenBFME. GPL-3.0.
// See GameLogic/Module/HealCrateCollide.h for target facts (RotWK 2.01) and donor facts (BFME2 1.06 / Zero Hour).

#include "GameLogic/Module/HealCrateCollide.h"
#include "GameLogic/SnapshotXfer.h"

#include "Common/Audio/AudioRequests.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/Team.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/MoneyEventModules.h"
#include "GameLogic/Object/Object.h"

#include <memory>
#include <stdexcept>
#include <vector>

namespace
{
constexpr float kHugeDamageAmount = 999999.0f; // RW 0xC11DB4

// Player::healAllObjects RW 0x6ABA9C -> TeamPrototype RW 0x7A18A7 -> Team RW 0x7A05FD -> Object::healCompletely RW 0x69067B: the player's team
// prototypes, each one's teams from the list head (the newest), their members newest first. The next member is read after the heal, so an object the
// heal itself makes (it joins at the head, behind the walk) is not healed.
void healAllObjects(GameLogic &logic, const Player *player)
{
	for (const auto &proto : logic.players().teams().prototypes())
	{
		if (proto->getControllingPlayer() != player)
		{
			continue;
		}
		const std::vector<Team *> teams = proto->teams();
		for (auto it = teams.rbegin(); it != teams.rend(); ++it)
		{
			for (Object *o = (*it)->getLastMember(); o; o = o->friend_teamPrev())
			{
				o->attemptHealing(kHugeDamageAmount, nullptr);
			}
		}
	}
}
} // namespace

bool HealCrateCollide::executeCrateBehavior(Object &other)
{
	// RW 0x8C0A02 (BFME2 0x8BC8B9)
	if (const Player *cratePlayer = other.getControllingPlayer())
	{
		healAllObjects(other.logic(), cratePlayer);
	}
	AudioApi::playMiscSoundAtPosition("CrateHeal", *other.getPosition()); // MiscAudio + 0x54, RW 0x6DA67E the position; no player is set
	return true;
}

void HealCrateCollide::xfer(Xfer &x)
{
	SnapshotXfer::version(x, 1, 1);
	xferCrateCollide(x);
}

void HealCrateCollide::registerClass(ModuleFactory &factory)
{
	// RW 0x65AF78 / create RW 0x650ECE / createData RW 0x650E7D
	factory.bindTypedData<CrateCollideModuleData>("HealCrateCollide", MODULETYPE_BEHAVIOR);
	factory.bindModuleProc("HealCrateCollide", MODULETYPE_BEHAVIOR,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const auto *typed = dynamic_cast<const CrateCollideModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error("HealCrateCollide: the module data is not typed");
			}
			return std::make_unique<HealCrateCollide>(thing, typed);
		});
}
