// OpenBFME. GPL-3.0.
// PreorderCreate applies the preorder model condition when construction completes.
#pragma once

#include "GameLogic/Module/BehaviorModule.h"

class ModuleFactory;

class PreorderCreate : public BehaviorModule, public CreateModuleInterface
{
public:
	OBFME_MODULE_XFER(PreorderCreate)
	PreorderCreate(Thing *thing, const ModuleData *data) : BehaviorModule(thing, data) {}
	CreateModuleInterface *getCreate() override { return this; }
	void onCreate() override {}
	void onBuildComplete() override;
	void crc(StateHasher &hasher) const override;
	static void registerClass(ModuleFactory &factory);
};
