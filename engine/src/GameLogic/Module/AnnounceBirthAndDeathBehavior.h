// OpenBFME. GPL-3.0.
// AnnounceBirthAndDeathBehavior: BehaviorModule (Create + Die) that notifies the client UI when its
// owner object is created (HeroInitialSpawn) and when it dies (HeroDeath).
//
// TARGET FACTS (RotWK 2.01 module-registry.json):
//   * Registered as Behavior module "AnnounceBirthAndDeathBehavior" (type 0, interface mask 10 / 0x0A =
//     MODULEINTERFACE_DIE | MODULEINTERFACE_CREATE, create RW 0x64C4CA, createData RW 0x654AD2,
//     registration site RW 0x6587E7, vtable RW 0xC07A30); no extra INI fields (tables: []).
//
// DONOR FACTS (BFME2 1.06 decomp G00485125.cpp, O0048515D.cpp, InGameUI.cpp:1995-2010):
//   * Inherits CreateModule + DieModuleInterface with no extra state fields.
//   * onCreate (RW 0x888439; BFME2 0x8851AD): TheInGameUI's HeroInitialSpawn notice (RW 0x6A1C9E; BFME2 0x6A123F).
//   * onDie (RW 0x888453; BFME2 0x8851C7): its HeroDeath notice (RW 0x6A1CE2; BFME2 0x6A1283).
//   * Both go to RW 0x6A03A9: nothing unless the template is of kind HERO and its controlling player is the local one; then the in-game notification box
//     shows the type of that name (RW 0x621E3A) with InGameUI.ini's HeroInitialSpawn / HeroDeath NotificationMessage (a label the game text does not have:
//     nothing) formatted with the hero's display name (RW 0x68FA0F), the object's button image as the icon (RW 0x73D0BA) and the message's Timeout.
//     It is a notice on the screen, not an Eva event; it has no position. The port stops before the box: S-7773.
//   * A loaded save shows no birth notice: the load makes every object for the neutral player's default team (RW 0x630BEC: ThePlayerList + 0x18, + 0x30C;
//     newObject RW 0x630CAA), so the local player test fails; the owner is restored by the object's own block afterwards.
//
// INFERENCE:
//   * Simulation notifies the client via ObjectClientHooks::announceBirth / announceDeath (never touching
//     UI singletons directly from simulation code, following lane SMOOTH-1).
//   * Native snapshot version 2 delegates to xferBehaviorModule; version 1 reads the pre-port
//     UnportedBehaviorModule shell (mask 0x0A does not include UPDATE, so xferBehaviorModule only).

#pragma once

#include "Common/INI.h"
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Module/DieModule.h"

class ModuleFactory;

class AnnounceBirthAndDeathBehaviorModuleData : public ModuleData
{
public:
	static void buildFieldParse(MultiIniFieldParse &p);
};

class AnnounceBirthAndDeathBehavior : public BehaviorModule, public CreateModuleInterface, public DieModuleInterface
{
public:
	OBFME_MODULE_XFER(AnnounceBirthAndDeathBehavior)
	AnnounceBirthAndDeathBehavior(Thing *thing, const AnnounceBirthAndDeathBehaviorModuleData *data);

	CreateModuleInterface *getCreate() override { return this; }
	DieModuleInterface *getDie() override { return this; }

	void onCreate() override;                        // RW 0x888439
	void onBuildComplete() override {}
	void onDie(const DieModuleInterface::Event &event) override; // RW 0x888453
	void crc(StateHasher &h) const override;

	static void registerClass(ModuleFactory &modules);
};
