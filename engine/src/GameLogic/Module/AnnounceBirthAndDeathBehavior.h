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
//   * onCreate (BFME2 0x004851AD): calls TheInGameUI->rva002A123F(getObject()) (HeroInitialSpawn).
//   * onDie (BFME2 0x004851C7): calls TheInGameUI->rva002A1283(getObject()) (HeroDeath).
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

	void onCreate() override;                        // BFME2 0x004851AD
	void onBuildComplete() override {}
	void onDie(const DieModuleInterface::Event &event) override; // BFME2 0x004851C7
	void crc(StateHasher &h) const override;

	static void registerClass(ModuleFactory &modules);
};
