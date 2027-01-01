// OpenBFME. GPL-3.0.
// DelayedLuaEventUpdate: sleeps until its scheduled wake frame, broadcasts a stored Lua event and
// argument list to matching alive same-map objects within its radius, then destroys its owner object.
//
// TARGET FACTS (RotWK 2.01 module-registry.json):
//   * registration site RW 0x658E0A, vtable RW 0xC07A30, mask 1 (Update), data table RW 0xC84858
//     (UpdateModuleData); no extra INI fields.
//   * RotWK update dispatch site noted in LuaScriptEngine.cpp as RW 0x8AC628.
//
// DONOR FACTS (BFME2 1.06 decomp O004A8D17.cpp, G004A8F52.cpp, DelayedLuaEventUpdate.h):
//   * ctor BFME2 0x004A8E7B (size 0x78): sleeps forever (UPDATE_SLEEP_FOREVER); zeroes event key (+0x20),
//     radius (+0x70 = 0.0f), affectAllies (+0x74 = false), affectEnemies (+0x75 = false), and event list (+0x24).
//   * setEvents BFME2 0x004A8F0B: sets event, args, radius, affectAllies, affectEnemies, and wakes in
//     (sleepFrames > 0 ? sleepFrames : 1) frames.
//   * update BFME2 0x004A8F52: builds relationship mask (ALLOW_NEUTRAL, plus ALLOW_ALLIES if +0x74,
//     plus ALLOW_ENEMIES if +0x75), iterates objects in range (+0x70, FROM_CENTER_2D, ITER_SORTED_NEAR_TO_FAR; the
//     distance type pushed is 0 in both games: RW 0x8AC69D, BFME2 0x8A8FC7 `push ebx` with ebx zeroed)
//     filtered by relationship, alive, and same map status; dispatches the Lua event to every hit != self;
//     destroys self and returns UPDATE_SLEEP_NONE.
//   * xfer BFME2 0x004A8E0A: UpdateModule::xfer + version 1 + radius, affectAllies, affectEnemies,
//     event key, and DelayedLuaEventList.
//
// INFERENCE:
//   * RotWK 2.01 runtime bodies follow the BFME2 1.06 decomp above; the RotWK registry confirms
//     identical update mask and UpdateModuleData table with zero extra fields.
//   * OpenBFME dispatches named Lua events via GameLogic::dispatchNamedScriptEvent(m_eventName, ...),
//     storing the event name string rather than a raw process-local NameKeyType, and uses LuaEventArgs
//     for the 3-argument DelayedLuaEventList.
//   * Snapshot version 2 stores UpdateModule + radius, affectAllies, affectEnemies, eventName, and
//     the 3 LuaEventArg entries; version 1 reads the pre-port UnportedUpdateModule shell
//     (xferUpdateModule + u32 legacyCalls) and resets all own fields to defaults.

#pragma once

#include "Common/INI.h"
#include "GameLogic/Module/UpdateModule.h"
#include "GameLogic/ScriptEngine/LuaHost.h"

#include <string>

class ModuleFactory;

class DelayedLuaEventUpdateModuleData : public ModuleData
{
public:
	static void buildFieldParse(MultiIniFieldParse &p);
};

class DelayedLuaEventUpdate : public UpdateModule
{
public:
	OBFME_MODULE_XFER(DelayedLuaEventUpdate)
	DelayedLuaEventUpdate(Thing *thing, const DelayedLuaEventUpdateModuleData *data);

	UpdateSleepTime update() override; // BFME2 0x004A8F52
	void crc(StateHasher &h) const override;

	// BFME2 0x004A8F0B: schedules the delayed Lua event broadcast.
	void setEvents(const std::string &eventName, const LuaEventArgs &args, unsigned sleepFrames, float radius, bool affectAllies, bool affectEnemies);

	const std::string &eventName() const { return m_eventName; }
	const LuaEventArgs &eventArgs() const { return m_args; }
	float radius() const { return m_radius; }
	bool affectAllies() const { return m_affectAllies; }
	bool affectEnemies() const { return m_affectEnemies; }

	static void registerClass(ModuleFactory &modules);

private:
	std::string m_eventName;
	LuaEventArgs m_args;
	float m_radius = 0.0f;
	bool m_affectAllies = false;
	bool m_affectEnemies = false;
};
