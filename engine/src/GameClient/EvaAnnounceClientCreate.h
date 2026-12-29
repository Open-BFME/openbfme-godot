// OpenBFME. GPL-3.0.
// EvaAnnounceClientCreate: ClientUpdate module that announces an Eva event (selected by the local player's
// relationship to the object's controlling player) after an optional delay when the drawable is created.
//
// TARGET FACTS (RotWK 2.01 module-registry.json & field-tables.json):
//   * Registered as ClientUpdate module "EvaAnnounceClientCreate" (type 2, mask 2048 / 0x800,
//     create RW 0x6527F1, createData RW 0x652829, site RW 0x65BC64, vtable RW 0xC07A30).
//   * Field table RW 0xC758E8:
//     - AnnouncementEventEnemy (+0x08, RW 0x5DE588: an Eva event name or "None"; an unknown name is INIException 3)
//     - AnnouncementEventAlly (+0x0C, RW 0x5DE588)
//     - AnnouncementEventOwner (+0x10, RW 0x5DE588)
//     - DelayBeforeAnnouncementMS (+0x14, RW 0x73A429 parseDurationUnsignedInt)
//     - OnlyIfVisible (+0x18, RW 0x42E558 parseBool)
//     - CountAsFirstSightedAnnoucement (+0x19, RW 0x42E558 parseBool; exact retail spelling)
//     - UseObjectsPosition (+0x1A, RW 0x42E558 parseBool)
//     - CreateFakeRadarEvent (+0x1B, RW 0x42E558 parseBool)
//
//   * Scheduled when the drawable is bound to its object, once (RW 0x8CDED6): frame = max(now + max(delay, 2), 7).
//   * clientUpdate RW 0x8CDF07 does what the donor's does (below). "Relationship" is the local player's to the controlling player (RW 0x6ADC43 -> 0x6ACEAF).
//   * Status bit 0x80 (RW 0x8CDF5B, Drawable + 0x114) is read by the first sighting announcement only (RW 0x678EC8): a drawable that has it does not
//     report its template's EvaOnFirstSightingEventEnemy / NonEnemy (+ 0x5B4 / + 0x5B8). The port has no such announcement yet: stop S-7774.
//
// DONOR FACTS (BFME2 1.06 decomp G004C999D.cpp, O004C9A06.cpp):
//   * EvaAnnounceClientCreateModuleData defaults: events EVA_INVALID, delay 0, all 4 bools false.
//   * clientUpdate (BFME2 0x004C9A82): when scheduled frame != 0 and <= TheGameLogic->getFrame(),
//     clears the scheduled frame; if OnlyIfVisible and drawable is hidden, returns; if CountAsFirstSightedAnnoucement,
//     sets drawable status bit 0x80; selects Owner/Ally/Enemy event based on localPlayer vs owner->getControllingPlayer()
//     (NEUTRAL maps to Enemy); if valid, calls TheEva->reportEvaEvent with position when UseObjectsPosition is true.
//   * CreateFakeRadarEvent is parsed in the field table but not read in clientUpdate (BFME2 0x004C9A82).
//
//   * Saved (RW 0x8CDDD7): the "scheduled" byte and, from version 2, the frame. The port saves no drawable: one a loaded save makes again announces
//     nothing, so one still waiting at the save is lost (stop S-7780).
//
// INFERENCE:
//   * OpenBFME stores Eva event names as strings (normalized with "None" -> empty) and reports through AudioApi::reportEva.
//   * Scheduling arms on creation/binding and resolves the target logic frame on the first clientUpdate tick so the module
//     does not depend on a global GameLogic singleton during Drawable construction.

#pragma once

#include "Common/INIDataTypes.h"
#include "Common/Module.h"

#include <cstdint>
#include <functional>
#include <string>

class ModuleFactory;
class MultiIniFieldParse;
class Object;
class Player;

class EvaAnnounceClientCreateModuleData : public ModuleData
{
public:
	std::string m_announcementEventEnemy;           ///< +0x08
	std::string m_announcementEventAlly;            ///< +0x0C
	std::string m_announcementEventOwner;           ///< +0x10
	std::uint32_t m_delayBeforeAnnouncementFrames = 0; ///< +0x14 (DelayBeforeAnnouncementMS in logic frames)
	bool m_onlyIfVisible = false;                   ///< +0x18
	bool m_countAsFirstSightedAnnouncement = false; ///< +0x19 (INI: CountAsFirstSightedAnnoucement)
	bool m_useObjectsPosition = false;              ///< +0x1A
	bool m_createFakeRadarEvent = false;            ///< +0x1B (parsed; not read in BFME2 0x004C9A82)

	static void buildFieldParse(MultiIniFieldParse &p);
};

class EvaAnnounceClientCreate : public DrawableModule
{
public:
	using ReportEvaFn = std::function<void(const std::string &eventName, const Coord3D *position)>;

	EvaAnnounceClientCreate(Thing *thing, const EvaAnnounceClientCreateModuleData *data);

	void onObjectCreated() override;
	void onDrawableBoundToObject() override;

	const EvaAnnounceClientCreateModuleData *data() const { return m_data; }
	void suppressForLoad(); ///< the drawable of a loaded save: nothing is announced (S-7780)
	bool isPending() const { return m_armed && !m_fired; }
	bool hasFired() const { return m_fired; }
	bool markedFirstSighted() const { return m_markedFirstSighted; }

	// BFME2 0x004C9A82: evaluates delay, visibility, and player relationship, invoking reportEva if due.
	// Returns true when an Eva event was reported on this call.
	bool clientUpdate(std::uint32_t logicFrame, const Object &owner, const Player &localPlayer, bool effectivelyHidden, const ReportEvaFn &reportEva);

	static void registerClass(ModuleFactory &modules);

private:
	const EvaAnnounceClientCreateModuleData *m_data;
	std::uint32_t m_announceFrame = 0;
	bool m_armed = false;
	bool m_scheduled = false;
	bool m_fired = false;
	bool m_markedFirstSighted = false;
};
