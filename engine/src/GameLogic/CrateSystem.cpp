// OpenBFME. GPL-3.0. CrateData parse: RW 0x0075EC76 / BFME2 0x0075CFEA.

#include "GameLogic/CrateSystem.h"

#include "Common/INIException.h"
#include "Common/Science.h"
#include "Common/AsciiString.h"
#include "GameLogic/WeaponNugget.h"

#include <cstdio>
#include <cstddef>
#include <utility>

namespace
{
const FieldParse kCrateFields[] = {
	{ "CreationChance", INI::parseReal, nullptr, (int)offsetof(CrateTemplateData, creationChance) },
	{ "VeterancyLevel", INI::parseIndexList, TheVeterancyNames, (int)offsetof(CrateTemplateData, veterancyLevel) },
	{ "KilledByType", ParseKindOfMask, nullptr, (int)offsetof(CrateTemplateData, killedByType) },
	{ "CrateObject", CrateSystem::parseCrateObject, nullptr, (int)offsetof(CrateTemplateData, possibleCrates) },
	{ "KillerScience", [](INI *ini, void *, void *store, const void *) {
		const char *token = ini->getNextToken();
		if (AsciiStringUtil::compareNoCase(token, "None") == 0)
		{
			*static_cast<int *>(store) = -1;
			return;
		}
		if (!TheScienceStore)
		{
			throw INIException(3, "TheScienceStore==NULL");
		}
		*static_cast<int *>(store) = TheScienceStore->friend_lookupScience(token);
	}, nullptr, (int)offsetof(CrateTemplateData, killerScience) },
	{ "OwnedByMaker", INI::parseBool, nullptr, (int)offsetof(CrateTemplateData, ownedByMaker) },
	{ nullptr, nullptr, nullptr, 0 }
};
}

void CrateSystem::registerBlock(INIBlockRegistry &registry)
{
	registry.registerBlock("CrateData", [this](INI *ini) { parseDefinition(ini); });
}

void CrateSystem::reset()
{
	for (auto it = m_templates.begin(); it != m_templates.end();)
	{
		TemplateRecord &record = it->second;
		if (record.createdByOverride)
		{
			it = m_templates.erase(it);
		}
		else
		{
			record.hasOverride = false;
			record.overrideData = CrateTemplateData{};
			++it;
		}
	}
}

const CrateTemplateData *CrateSystem::find(const std::string &name) const
{
	auto it = m_templates.find(AsciiStringUtil::lowered(name));
	if (it == m_templates.end())
	{
		return nullptr;
	}
	const TemplateRecord &record = it->second;
	return record.hasOverride ? &record.overrideData : record.hasBase ? &record.base : nullptr;
}

void CrateSystem::parseCrateObject(INI *ini, void *, void *store, const void *)
{
	CrateCreationEntry entry;
	entry.crateName = ini->getNextToken();
	INI::parseReal(ini, nullptr, &entry.chance, nullptr);
	static_cast<std::vector<CrateCreationEntry> *>(store)->push_back(std::move(entry));
}

void CrateSystem::parseDefinition(INI *ini)
{
	const std::string name = ini->getNextToken();
	if (name.empty())
	{
		throw INIException(3, "CrateData requires a name");
	}
	const std::string key = AsciiStringUtil::lowered(name);
	const INILoadType loadType = ini->getLoadType();
	auto it = m_templates.find(key);
	if (it == m_templates.end())
	{
		it = m_templates.emplace(key, TemplateRecord{}).first;
	}
	TemplateRecord &record = it->second;
	const bool alreadyDefined = record.hasBase || record.hasOverride;
	const bool isOverride = loadType == INI_LOAD_CREATE_OVERRIDES ||
		(loadType == INI_LOAD_CHILD_OBJECT && alreadyDefined) || record.hasOverride;
	CrateTemplateData data;
	if (isOverride)
	{
		if (record.hasOverride)
		{
			data = record.overrideData;
		}
		else if (record.hasBase)
		{
			data = record.base;
		}
		else if (const CrateTemplateData *defaults = find("DefaultCrate"))
		{
			data = *defaults;
		}
		record.createdByOverride = !record.hasBase;
		data.isOverride = true;
	}
	else
	{
		if (record.hasBase)
		{
			data = record.base;
		}
		// RW 0x0075EC04..0x0075EC2F (newCrateTemplate RW 0x0075EBB8 -> operator= RW 0x0075EADE):
		// retail copies DefaultCrate (including possibleCrates at +0x3C) into every new CrateData definition.
		else if (const CrateTemplateData *defaults = find("DefaultCrate"); defaults && name != "DefaultCrate")
		{
			data = *defaults;
		}
		data.isOverride = false;
	}
	data.name = name;
	ini->initFromINI(&data, kCrateFields);
	if (isOverride)
	{
		record.overrideData = std::move(data);
		record.hasOverride = true;
	}
	else
	{
		record.base = std::move(data);
		record.hasBase = true;
		record.hasOverride = false;
		record.createdByOverride = false;
	}
}
