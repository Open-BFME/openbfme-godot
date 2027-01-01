// OpenBFME. GPL-3.0.
// The CrateData block store used by CreateCrateDie (BFME2 CrateSystem, INI block 0x0035CFEA).

#pragma once

#include "Common/INI.h"
#include "GameLogic/BitFlags.h"

#include <string>
#include <unordered_map>
#include <vector>

struct CrateCreationEntry
{
	std::string crateName;
	float chance = 0.0f;
};

struct CrateTemplateData
{
	std::string name;
	bool isOverride = false;
	float creationChance = 0.0f;
	int veterancyLevel = 5;
	KindOfMaskType killedByType{};
	std::vector<CrateCreationEntry> possibleCrates;
	int killerScience = -1;
	bool ownedByMaker = false;
};

class CrateSystem
{
public:
	void registerBlock(INIBlockRegistry &registry);
	void reset();
	const CrateTemplateData *find(const std::string &name) const;
	void parseDefinition(INI *ini);
	static void parseCrateObject(INI *ini, void *instance, void *store, const void *userData);

private:
	struct TemplateRecord
	{
		CrateTemplateData base;
		CrateTemplateData overrideData;
		bool hasBase = false;
		bool hasOverride = false;
		bool createdByOverride = false;
	};
	std::unordered_map<std::string, TemplateRecord> m_templates;
};
