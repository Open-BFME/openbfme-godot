// OpenBFME. GPL-3.0.
//
// See W3DDrawModules.h.

#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDrawModules.h"

#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DBuffDraw.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DModelDraw.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DModelDrawVariants.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DStreakDraw.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DTreeDraw.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DLightDraw.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DBoatWakeModelDraw.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DDebrisDraw.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DLaserDraw.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DProjectileStreamDraw.h"
#include "GameEngineDevice/W3DDevice/GameClient/Drawable/Draw/W3DRopeDraw.h"

namespace
{
// Registry order of the 20 DRAW classes (module-registry.json).
const std::vector<W3DDrawClassInfo> kClasses = {
	{ "W3DBoatWakeModelDraw", W3D_DRAWKIND_NOT_DRAWN },
	{ "W3DBuffDraw", W3D_DRAWKIND_NOT_DRAWN },
	{ "W3DDebrisDraw", W3D_DRAWKIND_NOT_DRAWN },
	{ "W3DDefaultDraw", W3D_DRAWKIND_NOTHING },
	{ "W3DFloorDraw", W3D_DRAWKIND_FLOOR },
	{ "W3DHordeModelDraw", W3D_DRAWKIND_MODEL },
	{ "W3DLaserDraw", W3D_DRAWKIND_NOT_DRAWN },
	{ "W3DLightDraw", W3D_DRAWKIND_NOT_DRAWN },
	{ "W3DProjectileStreamDraw", W3D_DRAWKIND_NOT_DRAWN },
	{ "W3DPropDraw", W3D_DRAWKIND_PROP },
	{ "W3DQuadrupedDraw", W3D_DRAWKIND_MODEL },
	{ "W3DRopeDraw", W3D_DRAWKIND_NOT_DRAWN },
	{ "W3DSailModelDraw", W3D_DRAWKIND_MODEL },
	{ "W3DScriptedModelDraw", W3D_DRAWKIND_MODEL },
	{ "W3DStreakDraw", W3D_DRAWKIND_NOT_DRAWN },
	{ "W3DSupplyDraw", W3D_DRAWKIND_MODEL },
	{ "W3DTankDraw", W3D_DRAWKIND_MODEL },
	{ "W3DTornadoDraw", W3D_DRAWKIND_NOT_DRAWN },
	{ "W3DTreeDraw", W3D_DRAWKIND_TREE },
	{ "W3DTruckDraw", W3D_DRAWKIND_MODEL },
};
} // namespace

const std::vector<W3DDrawClassInfo> &W3DDrawModules::all()
{
	return kClasses;
}

const W3DDrawClassInfo *W3DDrawModules::find(const std::string &className)
{
	for (const W3DDrawClassInfo &c : kClasses)
	{
		if (className == c.name) // module class names are case sensitive (RW 0x655A0C decorated name key)
		{
			return &c;
		}
	}
	return nullptr;
}

void W3DDrawModules::registerTypedDrawModuleData(ModuleFactory &modules)
{
	modules.bindTypedData<W3DScriptedModelDrawModuleData>("W3DScriptedModelDraw", MODULETYPE_DRAW);
	modules.bindTypedData<W3DHordeModelDrawModuleData>("W3DHordeModelDraw", MODULETYPE_DRAW);
	modules.bindTypedData<W3DDefaultDrawModuleData>("W3DDefaultDraw", MODULETYPE_DRAW);
	modules.bindTypedData<W3DTreeDrawModuleData>("W3DTreeDraw", MODULETYPE_DRAW);
	modules.bindTypedData<W3DPropDrawModuleData>("W3DPropDraw", MODULETYPE_DRAW);
	modules.bindTypedData<W3DFloorDrawModuleData>("W3DFloorDraw", MODULETYPE_DRAW);
	modules.bindTypedData<W3DTruckDrawModuleData>("W3DTruckDraw", MODULETYPE_DRAW);
	modules.bindTypedData<W3DSailModelDrawModuleData>("W3DSailModelDraw", MODULETYPE_DRAW);
	modules.bindTypedData<W3DQuadrupedDrawModuleData>("W3DQuadrupedDraw", MODULETYPE_DRAW);
	modules.bindTypedData<W3DTankDrawModuleData>("W3DTankDraw", MODULETYPE_DRAW);
	modules.bindTypedData<W3DSupplyDrawModuleData>("W3DSupplyDraw", MODULETYPE_DRAW);
	modules.bindTypedData<W3DStreakDrawModuleData>("W3DStreakDraw", MODULETYPE_DRAW); // RENDER-1: RW 0x46473E / 0xBE39F8
	modules.bindTypedData<W3DLightDrawModuleData>("W3DLightDraw", MODULETYPE_DRAW); // LOCAL-28, both editions: RW 0x464626 / 0x00BDBB08, BFME2 0x464E2F / 0x00BCD918
	modules.bindTypedData<W3DBuffDrawModuleData>("W3DBuffDraw", MODULETYPE_DRAW); // both editions: RW 0xBE318C, BFME2 0xBCD2F4
	// BFME1 check across all five typed draw bindings:
	// - W3DBoatWakeModelDraw: absent from BFME1 (Open-BFME-1 W3DModuleFactory has no boats/wakes; 0 rows in bfme1/ini_fields.txt).
	// - W3DDebrisDraw: BFME1 (Open-BFME-1 W3DDebrisDrawModuleDataFactory.cpp) passes null FieldParse to initFromINI (same empty table).
	// - W3DLaserDraw: BFME1 bfme1/ini_fields.txt matches all 16 fields verbatim.
	// - W3DProjectileStreamDraw: unchanged 5-field Zero Hour table (Texture/Width/TileFactor/ScrollRate/MaxSegments); 0 rows in bfme1/ini_fields.txt.
	// - W3DRopeDraw: BFME1 (Open-BFME-1 W3DRopeDrawModuleDataFactory.cpp) passes null FieldParse to initFromINI (same empty table).
	modules.bindTypedData<W3DBoatWakeModelDrawModuleData>("W3DBoatWakeModelDraw", MODULETYPE_DRAW); // both editions: RW 0xBE3EC4 / BFME2 RVA 0x7CDEE4
	modules.bindTypedData<W3DDebrisDrawModuleData>("W3DDebrisDraw", MODULETYPE_DRAW); // both editions + BFME1: empty ModuleData table
	modules.bindTypedData<W3DLaserDrawModuleData>("W3DLaserDraw", MODULETYPE_DRAW); // both editions + BFME1: RW 0xBE1798 / BFME2 RVA 0x7CB840
	modules.bindTypedData<W3DProjectileStreamDrawModuleData>("W3DProjectileStreamDraw", MODULETYPE_DRAW); // both editions + ZH: RW 0xBE3F90 / BFME2 RVA 0x7CDFB0
	modules.bindTypedData<W3DRopeDrawModuleData>("W3DRopeDraw", MODULETYPE_DRAW); // both editions + BFME1: empty ModuleData table
}

std::vector<std::string> W3DDrawModules::notDrawnClasses()
{
	std::vector<std::string> out;
	for (const W3DDrawClassInfo &c : kClasses)
	{
		if (c.kind == W3D_DRAWKIND_NOT_DRAWN)
		{
			if (std::string(c.name) == "W3DLightDraw")
			{
				// lane LOCAL-28: no model, its light lives in the game's dynamic light pool (Drawable::addEntry builds the W3DLightDraw runtime)
				out.push_back("W3DLightDraw: no model, the light is drawn by the dynamic light pool (S-687)");
				continue;
			}
			const std::string name(c.name);
			if (name == "W3DBuffDraw")
				out.push_back(name + ": no draw module of its own, its model is drawn as a buff (GameClient/BuffDraw.h, S-4642)");
			else if (name == "W3DLaserDraw")
				out.push_back(name + ": client endpoint and width state is ported; beam mesh is not drawn (S-7800)");
			else if (name == "W3DBoatWakeModelDraw" || name == "W3DDebrisDraw" || name == "W3DProjectileStreamDraw" || name == "W3DRopeDraw")
				out.push_back(name + ": typed data and partial client helper state are not drawn (S-7860)");
			else
				out.push_back(name + ": effect draw, not drawn (S-113)");
		}
		else if (c.kind == W3D_DRAWKIND_NOTHING)
		{
			out.push_back(std::string(c.name) + ": draws nothing in a release build");
		}
	}
	return out;
}
