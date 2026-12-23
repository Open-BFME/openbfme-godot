// OpenBFME. GPL-3.0. ReplaceObjectUpdate (issue #632); editions: both RotWK 2.01 and BFME2 1.06, whose code is the same but for member offsets.
//
// The special ability that replaces the objects around its target point with others (retail use: the Create-A-Hero Word of Poultry power, levels 1 and 2).
//
// TARGET FACTS (read from each edition's game.dat):
//   * data (constructor RW 0x8B6BC9: SpecialAbilityUpdate's, then): the ReplaceObject blocks (RW + 0xD0), ReplaceRadius (+ 0xDC, 0), ReplaceFX (+ 0xE0, none),
//     Scatter (+ 0xE4, false); BFME2 has them 8 lower.
//   * triggerAbilityEffect (RW 0x8B6E38 / BFME2 0x8B2D28): SpecialAbilityUpdate's (RW 0x853EDF), then for each block, in order, the objects within
//     ReplaceRadius of the target point (module + 0x44) that pass the block's filter, are not the caster and are not dead; one held by a container that is
//     not a horde (Object + 0x27C, RW 0x68C866) is left alone.
//   * each one (RW 0x8B6D10 / BFME2 0x8B2C00): a name drawn from the block's (RW 0x8B6BA2: 0 .. count - 1, line 0x47), built complete at the victim's
//     position and angle for the neutral player (PlayerList + 0x18; BuildAssistant slot 0x38); on the new object ReplaceFX, and with Scatter and an AI the
//     command 0x2E from the caster (RW 0x881FF3 / BFME2 0x87ED64, CMD_FROM_AI). The victim goes whether or not something was made.
//   * the victim (RW 0x8B6B65 / BFME2 0x8B2A60): a damage from the caster with the kill flag, then destroyed.
//   * xfer RW 0x8B6AE3 / BFME2 0x8B29DE: SpecialAbilityUpdate's, then a version. No member of its own.
// NOT PORTED: what command 0x2E does (AI state 20, flee): AIUpdateInterface::aiFleeFromObject counts it (S-221), so the replacements stand where they appear.
// DONOR: Open-BFME/BFME2-Rebuild GameLogic/Object/Update/ReplaceObjectUpdate.cpp (the names).

#pragma once

#include "GameLogic/Module/SpecialAbilityModules.h"
#include "GameLogic/ObjectFilter.h"

#include <string>
#include <vector>

class ModuleFactory;

class ReplaceObjectUpdateModuleData : public SpecialAbilityUpdateModuleData
{
public:
	struct Entry
	{
		ObjectFilter targetFilter = ObjectFilter::parserDefault(); ///< TargetObjectFilter
		std::vector<std::string> replacements;                     ///< ReplacementObjectName
	};
	std::vector<Entry> m_entries;  ///< ReplaceObject (RW + 0xD0)
	float m_replaceRadius = 0.0f;  ///< ReplaceRadius (RW + 0xDC)
	std::string m_replaceFX;       ///< ReplaceFX (RW + 0xE0)
	bool m_scatter = false;        ///< Scatter (RW + 0xE4)
	static void buildFieldParse(MultiIniFieldParse &p);
};

class ReplaceObjectUpdate : public SpecialAbilityUpdate
{
public:
	OBFME_MODULE_XFER(ReplaceObjectUpdate)
	ReplaceObjectUpdate(Thing *thing, const ReplaceObjectUpdateModuleData *data) : SpecialAbilityUpdate(thing, data), m_replaceData(data) {}
	static void registerClass(ModuleFactory &factory);

protected:
	void triggerAbilityEffect() override; // RW 0x8B6E38 / BFME2 0x8B2D28

private:
	void replaceObject(Object &victim, const ReplaceObjectUpdateModuleData::Entry &entry); // RW 0x8B6D10 / BFME2 0x8B2C00
	const ReplaceObjectUpdateModuleData *m_replaceData;
};
