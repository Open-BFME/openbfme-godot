// OpenBFME. GPL-3.0.
// OpenContain as the concrete Behavior module exposed by ModuleFactory.

#pragma once

#include "GameLogic/Module/MoneyEventModules.h"
#include "GameLogic/Module/OpenContain.h"
#include "GameLogic/Object/Contain/OpenContainRuntime.h"

class MultiIniFieldParse;

// The retail OpenContain data is the OpenContain field block. The native factory needs a ModuleData
// object around that block; its default die mux is the base class's empty mux.
struct OpenContainBehaviorModuleData : ModuleData
{
	OpenContainModuleData m_open;
	DieMuxData m_dieMux;

	static void buildFieldParse(MultiIniFieldParse &p);
};
