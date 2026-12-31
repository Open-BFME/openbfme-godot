// OpenBFME. GPL-3.0.
// See GameClient/HeroNotices.h.
#include "GameClient/HeroNotices.h"

#include "Common/Thing/ThingTemplate.h"
#include "GameClient/ClientEvents.h"
#include "GameClient/CommandButtonHelp.h"
#include "GameClient/GUI/GameTextSource.h"
#include "GameClient/LocalizedText.h"

bool HeroNoticeSettings::load(ArchiveFileSystem *fs, const std::string *memory, HeroNoticeSettings &out, std::string *error)
{
	out = HeroNoticeSettings();
	for (const char *type : { "HeroInitialSpawn", "HeroRespawn", "HeroDeath" })
	{
		Row row;
		if (!loadInGameUiString(fs, memory, (std::string(type) + "NotificationMessage").c_str(), row.message, error) ||
			!loadInGameUiReal(fs, memory, (std::string(type) + "NotificationTimeout").c_str(), row.seconds, error))
		{
			out.rows.clear();
			return false;
		}
		out.rows[type] = row;
	}
	return true;
}

bool composeHeroNotice(const HeroNoticeSettings &settings, const ClientEvent &event, const GameTextSource *text, HeroNotice &out)
{
	const auto row = settings.rows.find(event.name);
	UnicodeString pattern;
	if (row == settings.rows.end() || !text || !event.tmpl || !text->fetch(row->second.message, pattern))
	{
		return false;
	}
	const std::u16string name = !event.heroName.empty() ? event.heroName : CommandButtonHelp::templateText(*event.tmpl->getFinalOverride(), "DisplayName", text);
	out.type = event.name;
	out.message = LocalizedText::format(pattern, { name });
	out.image = event.heroImage;
	out.timeoutMs = row->second.seconds > 0.0f ? (unsigned)(row->second.seconds * 1000.0f) : 0u;
	return true;
}
