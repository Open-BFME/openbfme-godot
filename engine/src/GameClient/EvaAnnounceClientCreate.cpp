// OpenBFME. GPL-3.0.
// See GameClient/EvaAnnounceClientCreate.h for sources, donor facts, and inference notes.

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Winvalid-offsetof"
#endif

#include "GameClient/EvaAnnounceClientCreate.h"

#include "Common/AsciiString.h"
#include "Common/INI.h"
#include "Common/Player.h"
#include "Common/Thing/ModuleFactory.h"
#include "GameLogic/ContainParseHooks.h"
#include "GameLogic/Object/Object.h"

#include <cstddef>
#include <algorithm>
#include <memory>
#include <stdexcept>

namespace
{
// RW 0x5DE588 -> 0x5DE0D8: "None" is no event, any other name must be one TheEva knows. The port keeps the name, not the index.
void parseEvaEventName(INI *ini, void *, void *store, const void *)
{
	const std::string name = ini->getNextToken();
	std::string &out = *static_cast<std::string *>(store);
	if (AsciiStringUtil::compareNoCase(name, "None") == 0)
	{
		out.clear();
		return;
	}
	const ContainParseHooks &hooks = TheContainParseHooks();
	if (!hooks.evaEventIndex)
	{
		throw INIException(8, "EVA event '%s' cannot be resolved: no TheEva lookup is installed (acceptance stop S-083)", name.c_str());
	}
	if (hooks.evaEventIndex(name) == -1)
	{
		throw INIException(3, "Expected a recognized Eva event name or 'None'; got '%s'", name.c_str()); // RW 0xBF2678
	}
	out = name;
}

#define EAC_OFF(m) (int)offsetof(EvaAnnounceClientCreateModuleData, m)
const FieldParse kEvaAnnounceClientCreateFieldParse[] = { // RW 0xC758E8
	{ "AnnouncementEventEnemy", parseEvaEventName, nullptr, EAC_OFF(m_announcementEventEnemy) },
	{ "AnnouncementEventAlly", parseEvaEventName, nullptr, EAC_OFF(m_announcementEventAlly) },
	{ "AnnouncementEventOwner", parseEvaEventName, nullptr, EAC_OFF(m_announcementEventOwner) },
	{ "DelayBeforeAnnouncementMS", INI::parseDurationUnsignedInt, nullptr, EAC_OFF(m_delayBeforeAnnouncementFrames) },
	{ "OnlyIfVisible", INI::parseBool, nullptr, EAC_OFF(m_onlyIfVisible) },
	{ "CountAsFirstSightedAnnoucement", INI::parseBool, nullptr, EAC_OFF(m_countAsFirstSightedAnnouncement) },
	{ "UseObjectsPosition", INI::parseBool, nullptr, EAC_OFF(m_useObjectsPosition) },
	{ "CreateFakeRadarEvent", INI::parseBool, nullptr, EAC_OFF(m_createFakeRadarEvent) },
	{ nullptr, nullptr, nullptr, 0 }
};
#undef EAC_OFF
} // namespace

void EvaAnnounceClientCreateModuleData::buildFieldParse(MultiIniFieldParse &p)
{
	p.add(kEvaAnnounceClientCreateFieldParse);
}

EvaAnnounceClientCreate::EvaAnnounceClientCreate(Thing *thing, const EvaAnnounceClientCreateModuleData *data)
	: DrawableModule(thing, data)
	, m_data(data)
{
	if (!m_data)
	{
		throw std::logic_error("EvaAnnounceClientCreate: the module data is not typed");
	}
}

void EvaAnnounceClientCreate::onObjectCreated()
{
	if (!m_fired)
	{
		m_armed = true;
	}
}

void EvaAnnounceClientCreate::onDrawableBoundToObject()
{
	if (!m_fired)
	{
		m_armed = true;
	}
}

void EvaAnnounceClientCreate::suppressForLoad()
{
	m_armed = false;
	m_fired = true;
}

bool EvaAnnounceClientCreate::clientUpdate(std::uint32_t logicFrame, const Object &owner, const Player &localPlayer, bool effectivelyHidden,
	const ReportEvaFn &reportEva)
{
	if (!m_armed || m_fired)
	{
		return false;
	}
	if (!m_scheduled)
	{
		// RW 0x8CDEDC .. 0x8CDF03: at least 2 frames from now, and never before frame 7
		m_announceFrame = std::max(logicFrame + std::max(m_data->m_delayBeforeAnnouncementFrames, 2u), 7u);
		m_scheduled = true;
	}
	if (logicFrame < m_announceFrame)
	{
		return false;
	}
	m_fired = true;
	m_armed = false;

	if (m_data->m_onlyIfVisible && effectivelyHidden)
	{
		return false;
	}
	if (m_data->m_countAsFirstSightedAnnouncement)
	{
		m_markedFirstSighted = true;
	}

	const std::string *eventName = nullptr;
	const Player *controller = owner.getControllingPlayer();
	if (controller == &localPlayer)
	{
		eventName = &m_data->m_announcementEventOwner;
	}
	else
	{
		switch (localPlayer.getRelationship(controller)) // RW 0x6ADC43 -> 0x6ACEAF: between the players; a team's own relations do not count
		{
		case ALLIES:
			eventName = &m_data->m_announcementEventAlly;
			break;
		case ENEMIES:
		case NEUTRAL:
			eventName = &m_data->m_announcementEventEnemy;
			break;
		default:
			break;
		}
	}

	if (!eventName || eventName->empty() || !reportEva)
	{
		return false;
	}
	const Coord3D *pos = m_data->m_useObjectsPosition ? owner.getPosition() : nullptr;
	reportEva(*eventName, pos);
	return true;
}

void EvaAnnounceClientCreate::registerClass(ModuleFactory &modules)
{
	static const char kName[] = "EvaAnnounceClientCreate"; // registration RW 0x65BC64
	modules.bindTypedData<EvaAnnounceClientCreateModuleData>(kName, MODULETYPE_CLIENT_UPDATE);
	modules.bindModuleProc(kName, MODULETYPE_CLIENT_UPDATE,
		[](Thing *thing, const ModuleData *data, const ModuleFactory::ModuleTemplate &) -> std::unique_ptr<Module> {
			const EvaAnnounceClientCreateModuleData *typed = dynamic_cast<const EvaAnnounceClientCreateModuleData *>(data);
			if (!typed)
			{
				throw std::logic_error(std::string(kName) + ": the module data is not typed");
			}
			return std::make_unique<EvaAnnounceClientCreate>(thing, typed);
		});
}
