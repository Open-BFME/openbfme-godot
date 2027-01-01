// OpenBFME. GPL-3.0.
//
// AnimatedParticleSysBoneClientUpdate: the ClientUpdate module that makes the particle systems on a model's bones follow the animated bones.
//
// TARGET FACTS (RotWK game.dat / BFME2 game.dat; both editions have the same bodies; no template of either has the module):
//   * registered at RW 0x65BA2A (ClientUpdate), create RW 0x6526F8, vtable RW 0xC75680; no fields: its data is the base's (RW 0x708243).
//   * clientUpdate RW 0x8CD472 (BFME2 0x8C9053): over the drawable's draw modules, the object draw interface's slot 27 with 0 (RW 0x4B6D5F / BFME2 0x4B75FF,
//     ported in GameClient/ParticleBoneFollow) until one answers true. That body always answers true, so only the FIRST model draw's systems follow; for a
//     model draw with ParticlesAttachedToAnimatedBones = Yes its own draw makes the same call again.
//   * it also counts its updates (+ 0x10, 0 at RW 0x8CD3FC / BFME2 0x8C8FE8); nothing reads the count, so it is not kept.
// PORT: the walk is GameClient/LiveFX's (followAnimatedBones), which asks the drawable for this module.

#pragma once

#include "Common/Module.h"

class Drawable;
class ModuleFactory;
class MultiIniFieldParse;

class AnimatedParticleSysBoneClientUpdateModuleData : public ModuleData
{
public:
	static void buildFieldParse(MultiIniFieldParse &p);
};

class AnimatedParticleSysBoneClientUpdate : public DrawableModule
{
public:
	AnimatedParticleSysBoneClientUpdate(Thing *thing, const AnimatedParticleSysBoneClientUpdateModuleData *data);
	static bool on(const Drawable &d); ///< the drawable has the module

	static void registerClass(ModuleFactory &modules);
};
