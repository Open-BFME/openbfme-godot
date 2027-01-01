// OpenBFME. GPL-3.0.
//
// ScriptActions: SET_CAVE_INDEX (action ordinal 228; parameters {14 UNIT, 0 INT}).
//
// TARGET FACTS, read in RotWK 2.01 and BFME2 1.06: RW 0x7C18C5 / BFME2 0x7C0E32: the named unit (RW 0x75A243), its first module with a cave interface
// (behaviour slot 0x40), that interface's slot 0 tryToSetCaveIndex(index) (RW 0x8698B4 / BFME2 0x8667D1). No unit or no cave module: nothing.

#include "GameLogic/ScriptEngine/ScriptActions.h"

#include "GameLogic/Object/Contain/CaveContain.h"
#include "GameLogic/ScriptEngine/ScriptEngine.h"

bool ScriptActions::executeCaveAction(ScriptEngine &engine, const ScriptActionRec &a, const std::string &name)
{
	if (name != "SET_CAVE_INDEX")
	{
		return false;
	}
	const std::string unitName = a.params.empty() ? std::string() : a.params[0].stringValue;
	const int index = a.params.size() > 1 ? a.params[1].intValue : 0;
	const Object *unit = engine.getUnitNamed(unitName);
	if (CaveContain *cave = unit ? CaveContain::of(*unit) : nullptr)
	{
		cave->tryToSetCaveIndex(index);
	}
	return true;
}
