// OpenBFME. GPL-3.0.
//
// W3DBuffDraw: the draw module of a buff's ThingTemplate (LeadershipBuffInfantryLvl1, HealingBuff ...). Only its data is used: BuffLogic::addBuff (RW 0x707FFF)
// takes the model and the pass from it, and W3DBuffBuffer draws every buff of the template (GameClient/BuffDraw.h; the look: W3D_Apply_Buff_Pass,
// w3dshadergen.h). No object is made from such a template, so there is no draw module instance.
//
// W3DBuffDrawModuleData: RW table 0xBE318C, two rows (ModelName + 0x08, PreDraw + 0x0C); BFME2 table 0xBCD2F4, the same two.

#pragma once

#include "Common/INI.h"
#include "Common/Module.h"

#include <string>

class W3DBuffDrawModuleData : public ModuleData
{
public:
	static void buildFieldParse(MultiIniFieldParse &p);

	std::string m_modelName; ///< +0x08 ModelName
	bool m_preDraw = false;  ///< +0x0C PreDraw: the glow is drawn first and depth tested; else over everything (RW 0x4D2549)
};
